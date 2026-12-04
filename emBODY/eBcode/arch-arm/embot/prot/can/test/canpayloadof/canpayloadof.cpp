/*
 * Copyright (C) 2026 MESH - Istituto Italiano di Tecnologia
 * Author:  Marco Accame
 * email:   marco.accame@iit.it
*/

// canpayloadof.cpp
// A command line tool that forms the CAN frame of an iCub CAN message from human values (floats in SI units)
// using the very same embot::prot::can classes that run on the boards:
// - the frame is formed with MSG::Sender::form(),
// - the effective values are obtained by parsing the frame back with MSG::Receiver::parse(),
//   so they are exactly the values that a board running embot::prot::can will use,
// - the line printed by MSG::Info::to_string() is the one a board would print.
// It can also decode a payload (--decode "65 00 70 00 10 00 20 0C").
//
// To add a message: write a former and a describer (or reuse the templates) and add an Entry to registry().

#include "embot_prot_can.h"
#include "embot_prot_can_motor_polling.h"

#include <array>
#include <cstdio>
#include <cstdlib>
#include <cerrno>
#include <cstdint>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace can = embot::prot::can;
namespace mo = embot::prot::can::motor;
namespace mp = embot::prot::can::motor::polling;

namespace {

    // ---------------------------------------------------------------------------------------------------------------
    // command line arguments: --name value or --name=value

    class Args
    {
    public:
        explicit Args(int argc, char *argv[])
        {
            for(int i = 1; i < argc; i++)
            {
                std::string a {argv[i]};
                if((a.size() < 3) || (a.compare(0, 2, "--") != 0))
                {
                    errors.push_back("unexpected argument '" + a + "'");
                    continue;
                }
                a = a.substr(2);
                const auto eq = a.find('=');
                if(std::string::npos != eq)
                {
                    values[a.substr(0, eq)] = a.substr(eq+1);
                }
                else if(switches.count(a) > 0)
                {
                    values[a] = "true";
                }
                else if((i+1) < argc)
                {
                    values[a] = argv[++i];
                }
                else
                {
                    errors.push_back("option --" + a + " needs a value");
                }
            }
            // --msg is an alias of --cmd
            if((values.count("msg") > 0) && (values.count("cmd") == 0))
            {
                values["cmd"] = values["msg"];
            }
            values.erase("msg");
        }

        bool has(const std::string &n) const { return values.count(n) > 0; }
        std::string get(const std::string &n) const { const auto it = values.find(n); return (values.end() != it) ? it->second : std::string {}; }
        std::vector<std::string> names() const { std::vector<std::string> r {}; for(const auto &v : values) { r.push_back(v.first); } return r; }

        std::vector<std::string> errors {};

    private:
        std::map<std::string, std::string> values {};
        const std::set<std::string> switches {"help", "list"};
    };

    // ---------------------------------------------------------------------------------------------------------------
    // parsing of numbers w/ full validation

    bool tofloat(const std::string &s, float &v)
    {
        if(s.empty()) { return false; }
        char *end {nullptr};
        errno = 0;
        v = std::strtof(s.c_str(), &end);
        return (0 == errno) && (nullptr != end) && ('\0' == *end);
    }

    bool toint(const std::string &s, long min, long max, long &v)
    {
        if(s.empty()) { return false; }
        char *end {nullptr};
        errno = 0;
        v = std::strtol(s.c_str(), &end, 0);   // base 0: it accepts also 0x..
        return (0 == errno) && (nullptr != end) && ('\0' == *end) && (v >= min) && (v <= max);
    }

    std::string tohex(const uint8_t *d, size_t n)
    {
        std::string r {};
        char b[4] = {0};
        for(size_t i = 0; i < n; i++)
        {
            std::snprintf(b, sizeof(b), "%02X", d[i]);
            r += (0 == i) ? std::string(b) : std::string(" ") + b;
        }
        return r;
    }

    std::string fmt(float v)
    {
        char b[32] = {0};
        std::snprintf(b, sizeof(b), "%.7g", v);
        return b;
    }

    // ---------------------------------------------------------------------------------------------------------------
    // description of a message

    struct Param
    {
        const char *name {""};
        const char *type {""};
        const char *unit {""};
        const char *defval {nullptr};   // nullptr means mandatory

        constexpr Param(const char *n, const char *t, const char *u, const char *d) : name(n), type(t), unit(u), defval(d) {}
        constexpr bool mandatory() const { return nullptr == defval; }
        std::string usage() const { return std::string("--") + name + " " + type + ((0 != unit[0]) ? std::string(" [") + unit + "]" : std::string {}); }
    };

    // it forms the frame. it adds warnings when the values are saturated or lose resolution. it returns false w/ an error
    using Former = bool (*)(const Args &args, can::Address from, can::Address to, can::Frame &frame, std::vector<std::string> &warnings, std::string &error);
    // it decodes a frame w/ the Receiver: effective has the values in SI units, tostring what Info::to_string() gives
    using Describer = bool (*)(const can::Frame &frame, std::string &effective, std::string &tostring);

    struct Entry
    {
        const char *cls {""};
        const char *cmd {""};
        uint8_t cmdvalue {0};
        std::vector<Param> params {};
        Former former {nullptr};
        Describer describer {nullptr};

        Entry(const char *cl, const char *cm, uint8_t cv, const std::vector<Param> &pa, Former fo, Describer de)
            : cls(cl), cmd(cm), cmdvalue(cv), params(pa), former(fo), describer(de) {}
    };

    // parameters common to every motor polling message
    const std::vector<Param> & commonparams()
    {
        static const std::vector<Param> c {
            {"motor", "0|1", "", "0"},
            {"from", "addr", "0..15", "0"},
            {"to", "addr", "0..15", "1"}
        };
        return c;
    }

    mo::MotIndex motindex(const Args &args)
    {
        long m {0};
        toint(args.has("motor") ? args.get("motor") : "0", 0, 1, m);
        return (0 == m) ? mo::MotIndex::one : mo::MotIndex::two;
    }

    // it gets a float parameter. it returns false and fills error if it is not a valid float
    bool getfloat(const Args &args, const char *name, float &v, std::string &error)
    {
        if(!tofloat(args.get(name), v))
        {
            error = std::string("--") + name + " needs a float, not '" + args.get(name) + "'";
            return false;
        }
        return true;
    }

    bool getint(const Args &args, const char *name, long min, long max, long &v, std::string &error)
    {
        if(!toint(args.get(name), min, max, v))
        {
            error = std::string("--") + name + " needs an integer in [" + std::to_string(min) + ", " + std::to_string(max) + "], not '" + args.get(name) + "'";
            return false;
        }
        return true;
    }

    // ---------------------------------------------------------------------------------------------------------------
    // the units of the PID gains. they are defined here (and not taken from embot) so that the tool builds also 
    // against robotology devel, which does not have PID::unit()

    const char * pidunit(mo::PIDtype t, mo::PID::Gain g)
    {
        constexpr std::array<const char *, 3> curr { "V/A", "V/(A s)", "V s/A" };               // current -> voltage
        constexpr std::array<const char *, 3> vel { "A/(deg/s)", "A/deg", "A s^2/deg" };        // velocity -> current
        constexpr std::array<const char *, 3> pos { "1/s", "1/s^2", "-" };                      // position -> velocity
        const size_t i = embot::core::tointegral(g);
        if(i >= 3) { return "?"; }
        switch(t)
        {
            case mo::PIDtype::CURR:     { return curr[i]; }
            case mo::PIDtype::VEL:
            case mo::PIDtype::VEL_CURR: { return vel[i]; }
            case mo::PIDtype::POS:      { return pos[i]; }
            default:                    { return "?"; }
        }
    }

    // ---------------------------------------------------------------------------------------------------------------
    // PID messages: SET_CURRENT_PID, SET_VELOCITY_PID (and in future SET_POS_PID, ...)

    std::vector<Param> pidparams(mo::PIDtype t)
    {
        using G = mo::PID::Gain;
        return {
            {"kp", "float", pidunit(t, G::P), nullptr},
            {"ki", "float", pidunit(t, G::I), nullptr},
            {"kd", "float", pidunit(t, G::D), nullptr},
            {"ks", "int", "0..15", "auto"}
        };
    }

    template<typename MSG, mo::PIDtype T>
    bool formPID(const Args &args, can::Address from, can::Address to, can::Frame &frame, std::vector<std::string> &warnings, std::string &error)
    {
        float p {0}, i {0}, d {0};
        if(!getfloat(args, "kp", p, error) || !getfloat(args, "ki", i, error) || !getfloat(args, "kd", d, error)) { return false; }

        mo::PID pid {};
        bool ok {true};
        if(args.has("ks") && ("auto" != args.get("ks")))
        {
            long ks {0};
            if(!getint(args, "ks", 0, mo::PID::maxshift, ks, error)) { return false; }
            ok = pid.load(T, p, i, d, static_cast<uint8_t>(ks));
        }
        else
        {
            ok = pid.load(T, p, i, d);
        }

        if(!ok)
        {
            warnings.push_back("at least one gain does not fit into int16_t and was saturated");
        }

        using G = mo::PID::Gain;
        const std::array<std::pair<const char *, float>, 3> asked { std::pair("kp", p), std::pair("ki", i), std::pair("kd", d) };
        const std::array<G, 3> gains {G::P, G::I, G::D};
        for(size_t n = 0; n < asked.size(); n++)
        {
            if((0.0f != asked[n].second) && (0.0f == pid.get(gains[n])))
            {
                warnings.push_back(std::string(asked[n].first) + " = " + fmt(asked[n].second) + " became 0 because of the common ks = " + std::to_string(pid.ks));
            }
        }

        const typename MSG::Info info {pid, motindex(args)};
        return MSG::Sender::form(frame, info, to, from);
    }

    template<typename MSG>
    bool describePID(const can::Frame &frame, std::string &effective, std::string &tostring)
    {
        typename MSG::Info info {};
        if(!MSG::Receiver::parse(info, frame)) { return false; }
        using G = mo::PID::Gain;
        const auto &pid = info.pid;
        effective = std::string("kp = ") + fmt(pid.get(G::P)) + " " + pidunit(pid.type, G::P) +
                    ", ki = " + fmt(pid.get(G::I)) + " " + pidunit(pid.type, G::I) +
                    ", kd = " + fmt(pid.get(G::D)) + " " + pidunit(pid.type, G::D) +
                    "   (ks = " + std::to_string(pid.ks) + ")";
        tostring = info.to_string();
        return true;
    }

    // ---------------------------------------------------------------------------------------------------------------
    // SET_CURRENT_LIMIT

    bool formCurrentLimit(const Args &args, can::Address from, can::Address to, can::Frame &frame, std::vector<std::string> &warnings, std::string &error)
    {
        float n {0}, p {0}, o {0};
        if(!getfloat(args, "nominal", n, error) || !getfloat(args, "peak", p, error) || !getfloat(args, "overload", o, error)) { return false; }
        mo::CurrentLimits cl {};
        if(!cl.load(n, p, o))
        {
            warnings.push_back("at least one current does not fit into int16_t [mA] and was saturated (max is 32.767 A)");
        }
        const mp::Message_SET_CURRENT_LIMIT::Info info {cl, motindex(args)};
        return mp::Message_SET_CURRENT_LIMIT::Sender::form(frame, info, to, from);
    }

    bool describeCurrentLimit(const can::Frame &frame, std::string &effective, std::string &tostring)
    {
        mp::Message_SET_CURRENT_LIMIT::Info info {};
        if(!mp::Message_SET_CURRENT_LIMIT::Receiver::parse(info, frame)) { return false; }
        const auto &c = info.currents;
        effective = std::string("nominal = ") + fmt(mo::Converter::to_ampere(c.nominal)) + " A, peak = " + fmt(mo::Converter::to_ampere(c.peak)) +
                    " A, overload = " + fmt(mo::Converter::to_ampere(c.overload)) + " A";
        tostring = info.to_string();
        return true;
    }

    // ---------------------------------------------------------------------------------------------------------------
    // SET_MOTOR_CONFIG

    using Flag = mo::MotorConfig::Flag;
    const std::vector<std::pair<const char *, Flag>> flagnames {
        {"encoder", Flag::hasRotorEncoder}, {"hall", Flag::hasHALLsensor}, {"tsens", Flag::hasTempSensor},
        {"index", Flag::hasRotorEncoderIndex}, {"speedenc", Flag::hasSpeedEncoder}, {"verbose", Flag::verbose}
    };

    // it accepts a number (e.g. 0x09) or a comma separated list of names (e.g. encoder,index) or none
    bool parseflags(const std::string &s, uint8_t &flags, std::string &error)
    {
        long v {0};
        if(toint(s, 0, 255, v)) { flags = static_cast<uint8_t>(v); return true; }
        mo::MotorConfig mc {};
        if("none" != s)
        {
            std::stringstream ss {s};
            std::string item {};
            while(std::getline(ss, item, ','))
            {
                bool found {false};
                for(const auto &f : flagnames)
                {
                    if(item == f.first) { mc.set(f.second); found = true; }
                }
                if(!found)
                {
                    error = "unknown flag '" + item + "'. use a number or a list of: none, encoder, hall, tsens, index, speedenc, verbose";
                    return false;
                }
            }
        }
        flags = mc.flags;
        return true;
    }

    bool formMotorConfig(const Args &args, can::Address from, can::Address to, can::Frame &frame, std::vector<std::string> &warnings, std::string &error)
    {
        uint8_t flags {0};
        long res {0}, off {0}, poles {0}, tol {0};
        if(!parseflags(args.get("flags"), flags, error)) { return false; }
        if(!getint(args, "resolution", -32768, 32767, res, error) || !getint(args, "indexoffset", -32768, 32767, off, error) ||
           !getint(args, "poles", 0, 255, poles, error) || !getint(args, "tolerance", 0, 255, tol, error)) { return false; }
        if(0 != (poles % 2))
        {
            warnings.push_back("--poles is the number of poles (not of pole pairs): an odd value is suspicious. the MBD boards use poles >> 1 as pole pairs");
        }
        const mo::MotorConfig mc {flags, static_cast<int16_t>(res), static_cast<int16_t>(off), static_cast<uint8_t>(poles), static_cast<uint8_t>(tol)};
        const mp::Message_SET_MOTOR_CONFIG::Info info {mc, motindex(args)};
        return mp::Message_SET_MOTOR_CONFIG::Sender::form(frame, info, to, from);
    }

    bool describeMotorConfig(const can::Frame &frame, std::string &effective, std::string &tostring)
    {
        mp::Message_SET_MOTOR_CONFIG::Info info {};
        if(!mp::Message_SET_MOTOR_CONFIG::Receiver::parse(info, frame)) { return false; }
        const auto &c = info.config;
        std::string fl {};
        for(const auto &f : flagnames)
        {
            if(c.check(f.second)) { fl += fl.empty() ? f.first : std::string(",") + f.first; }
        }
        effective = std::string("flags = ") + (fl.empty() ? "none" : fl) + ", resolution = " + std::to_string(c.rotorEncoderResolution) +
                    ", indexoffset = " + std::to_string(c.rotorIndexOffset) + ", poles = " + std::to_string(c.motorPoles) +
                    " (pole pairs = " + std::to_string(c.motorPoles >> 1) + "), tolerance = " + std::to_string(c.rotEncTolerance);
        tostring = info.to_string();
        return true;
    }

    // ---------------------------------------------------------------------------------------------------------------
    // the registry of the managed messages

    const std::vector<Entry> & registry()
    {
        using CMD = mp::CMD;
        static const std::vector<Entry> r {
            {"pollingMotorControl", "SET_CURRENT_LIMIT", embot::core::tointegral(CMD::SET_CURRENT_LIMIT),
                { {"nominal", "float", "A", nullptr}, {"peak", "float", "A", nullptr}, {"overload", "float", "A", nullptr} },
                formCurrentLimit, describeCurrentLimit},
            {"pollingMotorControl", "SET_CURRENT_PID", embot::core::tointegral(CMD::SET_CURRENT_PID),
                pidparams(mo::PIDtype::CURR),
                formPID<mp::Message_SET_CURRENT_PID, mo::PIDtype::CURR>, describePID<mp::Message_SET_CURRENT_PID>},
            {"pollingMotorControl", "SET_VELOCITY_PID", embot::core::tointegral(CMD::SET_VELOCITY_PID),
                pidparams(mo::PIDtype::VEL),
                formPID<mp::Message_SET_VELOCITY_PID, mo::PIDtype::VEL>, describePID<mp::Message_SET_VELOCITY_PID>},
            {"pollingMotorControl", "SET_MOTOR_CONFIG", embot::core::tointegral(CMD::SET_MOTOR_CONFIG),
                { {"flags", "list|int", "encoder,hall,tsens,index,speedenc,verbose", nullptr}, {"resolution", "int", "", nullptr},
                  {"indexoffset", "int", "", nullptr}, {"poles", "int", "number of poles", nullptr}, {"tolerance", "int", "", nullptr} },
                formMotorConfig, describeMotorConfig}
        };
        return r;
    }

    const Entry * find(const std::string &cls, const std::string &cmd)
    {
        for(const auto &e : registry())
        {
            if((cls == e.cls) && (cmd == e.cmd)) { return &e; }
        }
        return nullptr;
    }

    const Entry * find(const std::string &cls, uint8_t cmdvalue)
    {
        for(const auto &e : registry())
        {
            if((cls == e.cls) && (cmdvalue == e.cmdvalue)) { return &e; }
        }
        return nullptr;
    }

    // ---------------------------------------------------------------------------------------------------------------
    // printing

    void printlist()
    {
        std::printf("canpayloadof forms the CAN payload of an iCub CAN message from its values (and decodes it)\n\n");
        std::printf("usage:\n");
        std::printf("  canpayloadof --cls <class> --cmd <message>                   it tells which values the message needs\n");
        std::printf("  canpayloadof --cls <class> --cmd <message> --<value> ...     it prints the payload and the effective values\n");
        std::printf("  canpayloadof --cls <class> --decode \"65 00 70 00 10 00 20 0C\" it decodes a payload\n");
        std::printf("  (--msg is an alias of --cmd, --cls is pollingMotorControl if omitted)\n\n");
        std::printf("managed messages:\n");
        for(const auto &e : registry())
        {
            std::printf("  --cls %s --cmd %s\n", e.cls, e.cmd);
        }
    }

    void printneeds(const Entry &e)
    {
        std::string mand {}, opt {};
        auto add = [](std::string &s, const Param &p, bool withdefault)
        {
            s += (s.empty() ? "" : " ") + p.usage() + (withdefault ? std::string(" (default ") + p.defval + ")" : std::string {});
        };
        for(const auto &p : e.params) { p.mandatory() ? add(mand, p, false) : add(opt, p, true); }
        for(const auto &p : commonparams()) { add(opt, p, true); }
        std::printf("--cmd %s needs: %s\n", e.cmd, mand.c_str());
        std::printf("  optional: %s\n", opt.c_str());
    }

    // withid is false when we decode a payload only, so that the CAN ID is not known
    void printframe(const Entry &e, const can::Frame &frame, bool withid)
    {
        std::string effective {}, tostring {};
        std::printf("%s: payload = [%s]\n", e.cmd, tohex(frame.data, frame.size).c_str());
        if(e.describer(frame, effective, tostring))
        {
            std::printf("  corresponding to %s\n", effective.c_str());
            if(withid)
            {
                std::printf("  frame: id = 0x%03X (from %u to %u), size = %u\n", static_cast<unsigned>(frame.id),
                        static_cast<unsigned>(can::frame2sender(frame)), static_cast<unsigned>(frame.id & 0xF), static_cast<unsigned>(frame.size));
            }
            std::printf("  Info::to_string() on the receiver: %s\n", tostring.c_str());
        }
        else
        {
            std::printf("  the Receiver cannot parse it\n");
        }
    }

    int decode(const std::string &cls, const Args &args)
    {
        std::vector<uint8_t> bytes {};
        std::stringstream ss {args.get("decode")};
        std::string tok {};
        while(ss >> tok)
        {
            long v {0};
            if(!toint((tok.compare(0, 2, "0x") == 0) ? tok : "0x" + tok, 0, 255, v))
            {
                std::fprintf(stderr, "error: '%s' is not a byte in hex\n", tok.c_str());
                return 1;
            }
            bytes.push_back(static_cast<uint8_t>(v));
        }
        if(bytes.empty() || (bytes.size() > 8))
        {
            std::fprintf(stderr, "error: --decode needs from 1 to 8 bytes in hex\n");
            return 1;
        }
        const Entry *e = find(cls, static_cast<uint8_t>(bytes[0] & 0x7F));
        if(nullptr == e)
        {
            std::fprintf(stderr, "error: CMD = 0x%02X is not managed for --cls %s\n", bytes[0] & 0x7F, cls.c_str());
            return 1;
        }
        can::Frame frame {};
        frame.size = static_cast<uint8_t>(bytes.size());
        std::copy(bytes.begin(), bytes.end(), frame.data);
        printframe(*e, frame, false);
        return 0;
    }

} // namespace

int main(int argc, char *argv[])
{
    const Args args {argc, argv};
    for(const auto &er : args.errors) { std::fprintf(stderr, "error: %s\n", er.c_str()); }
    if(!args.errors.empty()) { return 1; }

    const std::string cls = args.has("cls") ? args.get("cls") : "pollingMotorControl";

    if(args.has("decode")) { return decode(cls, args); }

    if(!args.has("cmd") || args.has("help") || args.has("list"))
    {
        printlist();
        return args.has("cmd") ? 0 : (args.has("help") || args.has("list")) ? 0 : 1;
    }

    const Entry *e = find(cls, args.get("cmd"));
    if(nullptr == e)
    {
        std::fprintf(stderr, "error: --cls %s --cmd %s is not managed (yet)\n\n", cls.c_str(), args.get("cmd").c_str());
        printlist();
        return 1;
    }

    // unknown options
    std::set<std::string> known {"cls", "cmd"};
    for(const auto &p : e->params) { known.insert(p.name); }
    for(const auto &p : commonparams()) { known.insert(p.name); }
    for(const auto &n : args.names())
    {
        if(0 == known.count(n)) { std::fprintf(stderr, "error: --%s is not a value of %s\n", n.c_str(), e->cmd); return 1; }
    }

    // only --cmd: tell what is needed
    std::vector<std::string> missing {};
    bool anygiven {false};
    for(const auto &p : e->params)
    {
        if(args.has(p.name)) { anygiven = true; }
        else if(p.mandatory()) { missing.push_back(std::string("--") + p.name); }
    }
    if(!missing.empty())
    {
        if(anygiven)
        {
            std::string m {};
            for(const auto &s : missing) { m += " " + s; }
            std::fprintf(stderr, "error: missing%s\n", m.c_str());
        }
        printneeds(*e);
        return anygiven ? 1 : 0;
    }

    long from {0}, to {1}, motor {0};
    std::string error {};
    const bool okfrom = !args.has("from") || getint(args, "from", 0, 15, from, error);
    const bool okto = okfrom && (!args.has("to") || getint(args, "to", 0, 15, to, error));
    const bool okmotor = okto && (!args.has("motor") || getint(args, "motor", 0, 1, motor, error));
    if(!okmotor)
    {
        std::fprintf(stderr, "error: %s\n", error.c_str());
        return 1;
    }

    can::Frame frame {};
    std::vector<std::string> warnings {};
    if(!e->former(args, static_cast<can::Address>(from), static_cast<can::Address>(to), frame, warnings, error))
    {
        std::fprintf(stderr, "error: %s\n", error.c_str());
        return 1;
    }

    printframe(*e, frame, true);
    for(const auto &w : warnings) { std::printf("  warning: %s\n", w.c_str()); }
    return 0;
}
