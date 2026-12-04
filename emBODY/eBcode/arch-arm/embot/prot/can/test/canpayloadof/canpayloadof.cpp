/*
 * Copyright (C) 2026 MESH - Istituto Italiano di Tecnologia
 * Author:  Marco Accame
 * email:   marco.accame@iit.it
*/

// canpayloadof.cpp
// A command line tool that forms the CAN frame of an iCub CAN message from human values (floats in SI units)
// using the very same embot::prot::can classes that run on the boards:
// - the frame is formed with MSG::Sender::form(),
// - the effective values are obtained by parsing the frame back with MSG::Receiver::parse() (or, for the reply
//   of a GET, with MSG::Sender::parse()), so they are exactly the values that a board running embot::prot::can uses,
// - the line printed by Info::to_string() (or ReplyInfo::to_string()) is the one a board would print.
// It can also decode a frame: --decode "65 00 70 00 10 00 20 0C" [--id 0x001].
//
// To add a message: write a former and a describer (or reuse the templates) and add an Entry to registry().

#include "embot_prot_can.h"
#include "embot_prot_can_motor_polling.h"
#include "embot_prot_can_motor_periodic.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace can = embot::prot::can;
namespace mo = embot::prot::can::motor;
namespace mp = embot::prot::can::motor::polling;
namespace pe = embot::prot::can::motor::periodic;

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
    // parsing and printing of values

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

    std::string lower(std::string s)
    {
        std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return s;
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

    std::string hex(uint32_t v, int digits)
    {
        char b[16] = {0};
        std::snprintf(b, sizeof(b), "0x%0*X", digits, static_cast<unsigned>(v));
        return b;
    }

    std::string fmt(float v)
    {
        char b[32] = {0};
        std::snprintf(b, sizeof(b), "%.7g", v);
        return b;
    }

    // it parses up to n bytes in hex separated by spaces (e.g. "01 02 0a")
    bool tobytes(const std::string &s, size_t maxn, std::vector<uint8_t> &bytes, std::string &error)
    {
        bytes.clear();
        std::stringstream ss {s};
        std::string tok {};
        while(ss >> tok)
        {
            long v {0};
            if(!toint((tok.compare(0, 2, "0x") == 0) ? tok : "0x" + tok, 0, 255, v))
            {
                error = "'" + tok + "' is not a byte in hex";
                return false;
            }
            bytes.push_back(static_cast<uint8_t>(v));
        }
        if(bytes.size() > maxn)
        {
            error = "too many bytes: at most " + std::to_string(maxn);
            return false;
        }
        return true;
    }

    // a table of names for the values of an enum
    template<typename E, size_t N>
    using Names = std::array<std::pair<const char *, E>, N>;

    template<typename E, size_t N>
    bool lookup(const Names<E, N> &names, const std::string &s, E &e)
    {
        for(const auto &n : names)
        {
            if(lower(n.first) == lower(s)) { e = n.second; return true; }
        }
        return false;
    }

    template<typename E, size_t N>
    std::string nameof(const Names<E, N> &names, E e)
    {
        for(const auto &n : names)
        {
            if(n.second == e) { return n.first; }
        }
        return "unknown";
    }

    template<typename E, size_t N>
    std::string listof(const Names<E, N> &names)
    {
        std::string r {};
        for(const auto &n : names) { r += (r.empty() ? "" : "|") + std::string(n.first); }
        return r;
    }

    constexpr Names<mo::ControlMode, 9> controlmodes {{
        {"Idle", mo::ControlMode::Idle}, {"Position", mo::ControlMode::Position}, {"ForceIdle", mo::ControlMode::ForceIdle},
        {"Current", mo::ControlMode::Current}, {"SpeedVoltage", mo::ControlMode::SpeedVoltage}, {"SpeedCurrent", mo::ControlMode::SpeedCurrent},
        {"OpenLoop", mo::ControlMode::OpenLoop}, {"NotConfigured", mo::ControlMode::NotConfigured}, {"HWfault", mo::ControlMode::HWfault}
    }};

    constexpr Names<mo::pid::Type, 4> pidtypes {{
        {"CURR", mo::pid::Type::CURR}, {"VEL", mo::pid::Type::VEL}, {"POS", mo::pid::Type::POS}, {"VEL_CURR", mo::pid::Type::VEL_CURR}
    }};

    constexpr Names<mo::pid::Param, 8> pidparams {{
        {"LOCK", mo::pid::Param::LOCK}, {"UNLOCK", mo::pid::Param::UNLOCK}, {"KP", mo::pid::Param::KP}, {"KI", mo::pid::Param::KI},
        {"KD", mo::pid::Param::KD}, {"LIMINTEGRAL", mo::pid::Param::LIMINTEGRAL}, {"LIMOUTPUT", mo::pid::Param::LIMOUTPUT}, {"KFF", mo::pid::Param::KFF}
    }};

    constexpr Names<mo::motorparam::ID, 4> motorparamids {{
        {"GENERIC", mo::motorparam::ID::GENERIC}, {"BEMF", mo::motorparam::ID::BEMF}, {"HALL", mo::motorparam::ID::HALL}, {"ELECTR_VMAX", mo::motorparam::ID::ELECTR_VMAX}
    }};

    constexpr Names<mo::generic::ID, 2> genericids {{
        {"GENERIC", mo::generic::ID::GENERIC}, {"TargetPOS", mo::generic::ID::TargetPOS}
    }};

    using TargetType = pe::Message_TARGETS::Info::Type;
    constexpr Names<TargetType, 5> targettypes {{
        {"raw", TargetType::RAW}, {"current", TargetType::CURRENT}, {"voltage", TargetType::VOLTAGE}, {"velocity", TargetType::VELOCITY}, {"position", TargetType::POSITION}
    }};

    constexpr Names<mo::motorparam::vHALL::SwapMode, 2> swapmodes {{
        {"none", mo::motorparam::vHALL::SwapMode::none}, {"bc", mo::motorparam::vHALL::SwapMode::bc}
    }};

    constexpr Names<can::Board, 18> boards {{
        {"mtb", can::Board::mtb}, {"strain", can::Board::strain}, {"mais", can::Board::mais}, {"mtb4", can::Board::mtb4},
        {"strain2", can::Board::strain2}, {"rfe", can::Board::rfe}, {"sg3", can::Board::sg3}, {"psc", can::Board::psc},
        {"mtb4w", can::Board::mtb4w}, {"pmc", can::Board::pmc}, {"amcbldc", can::Board::amcbldc}, {"bms", can::Board::bms},
        {"mtb4c", can::Board::mtb4c}, {"amc_mot", can::Board::amc_mot}, {"strain2c", can::Board::strain2c}, {"bat", can::Board::bat},
        {"amcfoc_mot", can::Board::amcfoc_mot}, {"amcmj1_mot", can::Board::amcmj1_mot}
    }};

    constexpr Names<can::Clas, 2> classes {{
        {"pollingMotorControl", can::Clas::pollingMotorControl}, {"periodicMotorControl", can::Clas::periodicMotorControl}
    }};

    // the units of the PID gains. they are defined here (and not taken from embot) so that the tool builds also
    // against robotology devel, which does not have PID::unit()
    const char * pidunit(mo::PIDtype t, mo::PID::Gain g)
    {
        constexpr std::array<const char *, 3> curr { "V/A", "V/(A s)", "V s/A" };               // current -> voltage
        constexpr std::array<const char *, 3> vel { "A/(deg/s)", "A/deg", "A s^2/deg" };        // velocity -> current
        constexpr std::array<const char *, 3> pos { "1/s", "1/s^2", "dimensionless" };                      // position -> velocity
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

    const char * targetunit(TargetType t)
    {
        switch(t)
        {
            case TargetType::CURRENT:   { return "A"; }
            case TargetType::VOLTAGE:   { return "%"; }
            case TargetType::VELOCITY:  { return "deg/s"; }
            case TargetType::POSITION:  { return "deg"; }
            default:                    { return "raw"; }
        }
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

    // what a describer gives
    struct Result
    {
        std::string kind {};        // "", "request" or "reply"
        std::string effective {};   // the values in SI units
        std::string tostring {};    // what embot prints
        std::string who {};         // who prints tostring
    };

    // it forms the frame. it adds warnings when the values are saturated or lose resolution. it returns false w/ an error
    using Former = bool (*)(const Args &args, can::Address from, can::Address to, can::Frame &frame, std::vector<std::string> &warnings, std::string &error);
    // it decodes a frame w/ the embot classes
    using Describer = bool (*)(const can::Frame &frame, const Args &args, Result &result);

    struct Entry
    {
        can::Clas clas {can::Clas::pollingMotorControl};
        const char *cmd {""};
        uint8_t cmdvalue {0};
        std::vector<Param> params {};
        Former former {nullptr};        // nullptr: decode only
        Describer describer {nullptr};
        const char *note {""};

        Entry(can::Clas cl, const char *cm, uint8_t cv, const std::vector<Param> &pa, Former fo, Describer de, const char *no)
            : clas(cl), cmd(cm), cmdvalue(cv), params(pa), former(fo), describer(de), note(no) {}

        bool polling() const { return can::Clas::pollingMotorControl == clas; }
    };

    std::string clsname(can::Clas c) { return nameof(classes, c); }

    // parameters common to the messages of a class
    const std::vector<Param> & commonparams(can::Clas c)
    {
        static const std::vector<Param> polling {
            {"motor", "0|1", "", "0"},
            {"from", "addr", "0..15", "0"},
            {"to", "addr", "0..15", "1"}
        };
        static const std::vector<Param> periodic {
            {"from", "addr", "0..15", "0"}
        };
        return (can::Clas::pollingMotorControl == c) ? polling : periodic;
    }

    mo::MotIndex motindex(const Args &args)
    {
        long m {0};
        toint(args.has("motor") ? args.get("motor") : "0", 0, 1, m);
        return (0 == m) ? mo::MotIndex::one : mo::MotIndex::two;
    }

    std::string motorof(mo::MotIndex m) { return (mo::MotIndex::one == m) ? "0" : "1"; }

    bool getfloat(const Args &args, const char *name, float &v, std::string &error)
    {
        if(!args.has(name))
        {
            error = std::string("missing --") + name;
            return false;
        }
        if(!tofloat(args.get(name), v))
        {
            error = std::string("--") + name + " needs a float, not '" + args.get(name) + "'";
            return false;
        }
        return true;
    }

    // as getfloat() but if the option is absent it gives defval
    bool getfloat(const Args &args, const char *name, float defval, float &v, std::string &error)
    {
        if(!args.has(name)) { v = defval; return true; }
        return getfloat(args, name, v, error);
    }

    bool getint(const Args &args, const char *name, long min, long max, long &v, std::string &error)
    {
        if(!args.has(name))
        {
            error = std::string("missing --") + name;
            return false;
        }
        if(!toint(args.get(name), min, max, v))
        {
            error = std::string("--") + name + " needs an integer in [" + std::to_string(min) + ", " + std::to_string(max) + "], not '" + args.get(name) + "'";
            return false;
        }
        return true;
    }

    template<typename E, size_t N>
    bool getname(const Args &args, const char *name, const Names<E, N> &names, E &e, std::string &error)
    {
        if(!args.has(name))
        {
            error = std::string("missing --") + name + " (" + listof(names) + ")";
            return false;
        }
        if(!lookup(names, args.get(name), e))
        {
            error = std::string("--") + name + " needs one of " + listof(names) + ", not '" + args.get(name) + "'";
            return false;
        }
        return true;
    }

    // ---------------------------------------------------------------------------------------------------------------
    // PID messages w/ int16_t gains: SET_CURRENT_PID, SET_VELOCITY_PID, SET_POS_PID and the replies of their GET

    std::vector<Param> pidgainparams(mo::PIDtype t)
    {
        using G = mo::PID::Gain;
        return {
            {"kp", "float", pidunit(t, G::P), nullptr},
            {"ki", "float", pidunit(t, G::I), nullptr},
            {"kd", "float", pidunit(t, G::D), nullptr},
            {"ks", "int", "0..15", "auto"}
        };
    }

    std::string effPID(const mo::PID &pid)
    {
        using G = mo::PID::Gain;
        return std::string("kp = ") + fmt(pid.get(G::P)) + " " + pidunit(pid.type, G::P) +
               ", ki = " + fmt(pid.get(G::I)) + " " + pidunit(pid.type, G::I) +
               ", kd = " + fmt(pid.get(G::D)) + " " + pidunit(pid.type, G::D) +
               "   (ks = " + std::to_string(pid.ks) + ")";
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
    bool describePID(const can::Frame &frame, const Args &, Result &r)
    {
        typename MSG::Info info {};
        if(!MSG::Receiver::parse(info, frame)) { return false; }
        r.effective = effPID(info.pid) + ", motor " + motorof(info.motorindex);
        r.tostring = info.to_string();
        return true;
    }

    // ---------------------------------------------------------------------------------------------------------------
    // SET_CURRENT_LIMIT

    std::string effCurrentLimits(const mo::CurrentLimits &c)
    {
        return std::string("nominal = ") + fmt(mo::Converter::to_ampere(c.nominal)) + " A, peak = " + fmt(mo::Converter::to_ampere(c.peak)) +
               " A, overload = " + fmt(mo::Converter::to_ampere(c.overload)) + " A";
    }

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

    bool describeCurrentLimit(const can::Frame &frame, const Args &, Result &r)
    {
        mp::Message_SET_CURRENT_LIMIT::Info info {};
        if(!mp::Message_SET_CURRENT_LIMIT::Receiver::parse(info, frame)) { return false; }
        r.effective = effCurrentLimits(info.currents) + ", motor " + motorof(info.motorindex);
        r.tostring = info.to_string();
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

    std::string effMotorConfig(const mo::MotorConfig &c)
    {
        std::string fl {};
        for(const auto &f : flagnames)
        {
            if(c.check(f.second)) { fl += fl.empty() ? f.first : std::string(",") + f.first; }
        }
        return std::string("flags = ") + (fl.empty() ? "none" : fl) + ", resolution = " + std::to_string(c.rotorEncoderResolution) +
               ", indexoffset = " + std::to_string(c.rotorIndexOffset) + ", poles = " + std::to_string(c.motorPoles) +
               " (pole pairs = " + std::to_string(c.motorPoles >> 1) + "), tolerance = " + std::to_string(c.rotEncTolerance);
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

    bool describeMotorConfig(const can::Frame &frame, const Args &, Result &r)
    {
        mp::Message_SET_MOTOR_CONFIG::Info info {};
        if(!mp::Message_SET_MOTOR_CONFIG::Receiver::parse(info, frame)) { return false; }
        r.effective = effMotorConfig(info.config) + ", motor " + motorof(info.motorindex);
        r.tostring = info.to_string();
        return true;
    }

    // ---------------------------------------------------------------------------------------------------------------
    // SET_CONTROL_MODE

    std::string effControlMode(mo::ControlMode cm)
    {
        return std::string("mode = ") + nameof(controlmodes, cm) + " (" + hex(mo::Converter::convert(cm), 2) + ")";
    }

    bool formControlMode(const Args &args, can::Address from, can::Address to, can::Frame &frame, std::vector<std::string> &, std::string &error)
    {
        mo::ControlMode cm {mo::ControlMode::Idle};
        if(!getname(args, "mode", controlmodes, cm, error)) { return false; }
        const mp::Message_SET_CONTROL_MODE::Info info {cm, motindex(args)};
        return mp::Message_SET_CONTROL_MODE::Sender::form(frame, info, to, from);
    }

    bool describeControlMode(const can::Frame &frame, const Args &, Result &r)
    {
        mp::Message_SET_CONTROL_MODE::Info info {};
        if(!mp::Message_SET_CONTROL_MODE::Receiver::parse(info, frame)) { return false; }
        r.effective = effControlMode(info.controlmode) + ", motor " + motorof(info.motorindex);
        r.tostring = info.to_string();
        return true;
    }

    // ---------------------------------------------------------------------------------------------------------------
    // SET_TEMPERATURE_LIMIT

    bool formTemperatureLimit(const Args &args, can::Address from, can::Address to, can::Frame &frame, std::vector<std::string> &, std::string &error)
    {
        long v {0};
        if(!getint(args, "limit", -32768, 32767, v, error)) { return false; }
        const mp::Message_SET_TEMPERATURE_LIMIT::Info info {static_cast<int16_t>(v), motindex(args)};
        return mp::Message_SET_TEMPERATURE_LIMIT::Sender::form(frame, info, to, from);
    }

    bool describeTemperatureLimit(const can::Frame &frame, const Args &, Result &r)
    {
        mp::Message_SET_TEMPERATURE_LIMIT::Info info {};
        if(!mp::Message_SET_TEMPERATURE_LIMIT::Receiver::parse(info, frame)) { return false; }
        r.effective = std::string("hardware limit = ") + std::to_string(info.hardwarelimit) + " [raw, it depends on the sensor], motor " + motorof(info.motorindex);
        r.tostring = info.to_string();
        return true;
    }

    // ---------------------------------------------------------------------------------------------------------------
    // SET_MOTOR_PARAM (and the reply of GET_MOTOR_PARAM)

    namespace mpar = embot::prot::can::motor::motorparam;

    std::string effMotorParam(const mpar::Descriptor &d)
    {
        const mpar::ID id = d.getID();
        std::string r = std::string("id = ") + nameof(motorparamids, id) + ", ";
        switch(id)
        {
            case mpar::ID::BEMF:
            {
                const mpar::Data<mpar::vBEMF> v {d.getdata()};
                r += "kbemf = " + fmt(v.value().kbemf) + " [?]";
            } break;
            case mpar::ID::HALL:
            {
                const mpar::Data<mpar::vHALL> v {d.getdata()};
                r += "offset = " + std::to_string(v.value().offset) + " deg, swap = " + nameof(swapmodes, v.value().swapmode);
            } break;
            case mpar::ID::ELECTR_VMAX:
            {
                const mpar::Data<mpar::vELECTR_VMAX> v {d.getdata()};
                r += "vmax = " + fmt(v.value().vmax) + " V";
            } break;
            default:
            {
                r += "data = [" + tohex(d.getdata(), 6) + "]";
            } break;
        }
        return r;
    }

    bool formMotorParam(const Args &args, can::Address from, can::Address to, can::Frame &frame, std::vector<std::string> &, std::string &error)
    {
        mpar::ID id {mpar::ID::NONE};
        if(!getname(args, "id", motorparamids, id, error)) { return false; }
        mpar::Descriptor desc {};
        switch(id)
        {
            case mpar::ID::BEMF:
            {
                mpar::Data<mpar::vBEMF> v {};
                if(!getfloat(args, "kbemf", v.value().kbemf, error)) { return false; }
                desc.load(id, v.serialize());
            } break;
            case mpar::ID::HALL:
            {
                mpar::Data<mpar::vHALL> v {};
                long off {0};
                if(!getint(args, "offset", -32768, 32767, off, error)) { return false; }
                v.value().offset = static_cast<int16_t>(off);
                if(args.has("swap") && !getname(args, "swap", swapmodes, v.value().swapmode, error)) { return false; }
                desc.load(id, v.serialize());
            } break;
            case mpar::ID::ELECTR_VMAX:
            {
                mpar::Data<mpar::vELECTR_VMAX> v {};
                if(!getfloat(args, "vmax", v.value().vmax, error)) { return false; }
                desc.load(id, v.serialize());
            } break;
            default:
            {
                std::vector<uint8_t> b {};
                if(!tobytes(args.get("data"), 6, b, error)) { error = "--data: " + error; return false; }
                b.resize(6, 0);
                desc.load(id, b.data());
            } break;
        }
        const mp::Message_SET_MOTOR_PARAM::Info info {desc, motindex(args)};
        return mp::Message_SET_MOTOR_PARAM::Sender::form(frame, info, to, from);
    }

    bool describeMotorParam(const can::Frame &frame, const Args &, Result &r)
    {
        mp::Message_SET_MOTOR_PARAM::Info info {};
        if(!mp::Message_SET_MOTOR_PARAM::Receiver::parse(info, frame)) { return false; }
        r.effective = effMotorParam(info.descriptor) + ", motor " + motorof(info.motorindex);
        r.tostring = info.to_string();
        return true;
    }

    // ---------------------------------------------------------------------------------------------------------------
    // SET (and the reply of GET)

    namespace gen = embot::prot::can::motor::generic;

    std::string effGeneric(const gen::Descriptor &d)
    {
        const gen::ID id = d.getID();
        std::string r = std::string("id = ") + nameof(genericids, id) + ", ";
        if(gen::ID::TargetPOS == id)
        {
            const gen::Data<gen::vTargetPOS> v {d.getdata()};
            r += "position = " + fmt(v.value().position) + " deg, withvelocity = " + fmt(static_cast<float>(v.value().withvelocity)) + " deg/s";
        }
        else
        {
            r += "data = [" + tohex(d.getdata(), 6) + "]";
        }
        return r;
    }

    bool formGeneric(const Args &args, can::Address from, can::Address to, can::Frame &frame, std::vector<std::string> &warnings, std::string &error)
    {
        gen::ID id {gen::ID::NONE};
        if(!getname(args, "id", genericids, id, error)) { return false; }
        gen::Descriptor desc {};
        if(gen::ID::TargetPOS == id)
        {
            gen::Data<gen::vTargetPOS> v {};
            float pos {0}, vel {0};
            if(!getfloat(args, "position", pos, error) || !getfloat(args, "withvelocity", 0.0f, vel, error)) { return false; }
            v.value().position = pos;
            v.value().withvelocity = static_cast<_Float16>(vel);
            const float back = static_cast<float>(v.value().withvelocity);
            if(back != vel)
            {
                warnings.push_back("withvelocity = " + fmt(vel) + " is transported as float16: it becomes " + fmt(back));
            }
            desc.load(id, v.serialize());
        }
        else
        {
            std::vector<uint8_t> b {};
            if(!tobytes(args.get("data"), 6, b, error)) { error = "--data: " + error; return false; }
            b.resize(6, 0);
            desc.load(id, b.data());
        }
        const mp::Message_SET::Info info {desc, motindex(args)};
        return mp::Message_SET::Sender::form(frame, info, to, from);
    }

    bool describeGeneric(const can::Frame &frame, const Args &, Result &r)
    {
        mp::Message_SET::Info info {};
        if(!mp::Message_SET::Receiver::parse(info, frame)) { return false; }
        r.effective = effGeneric(info.descriptor) + ", motor " + motorof(info.motorindex);
        r.tostring = info.to_string();
        return true;
    }

    // ---------------------------------------------------------------------------------------------------------------
    // SET_PID (and the reply of GET_PID): the value is a float

    std::string effPidDescriptor(const mo::pid::Descriptor &d)
    {
        return std::string("type = ") + nameof(pidtypes, d.getType()) + ", param = " + nameof(pidparams, d.getParam()) + ", value = " + fmt(d.getValue());
    }

    bool formSetPID(const Args &args, can::Address from, can::Address to, can::Frame &frame, std::vector<std::string> &, std::string &error)
    {
        mo::pid::Type t {mo::pid::Type::NONE};
        mo::pid::Param p {mo::pid::Param::NONE};
        float v {0};
        if(!getname(args, "type", pidtypes, t, error) || !getname(args, "param", pidparams, p, error) || !getfloat(args, "value", 0.0f, v, error)) { return false; }
        const mo::pid::Descriptor desc {t, p, v};
        const mp::Message_SET_PID::Info info {desc, motindex(args)};
        return mp::Message_SET_PID::Sender::form(frame, info, to, from);
    }

    bool describeSetPID(const can::Frame &frame, const Args &, Result &r)
    {
        mp::Message_SET_PID::Info info {};
        if(!mp::Message_SET_PID::Receiver::parse(info, frame)) { return false; }
        r.effective = effPidDescriptor(info.descriptor) + ", motor " + motorof(info.motorindex);
        r.tostring = info.to_string();
        return true;
    }

    // ---------------------------------------------------------------------------------------------------------------
    // the GET messages: the request is formed / parsed as the others, the reply is parsed by the sender of the request.
    // a frame is a request if its size is <= REQSIZE, otherwise it is a reply

    template<typename MSG>
    bool formGETmotor(const Args &args, can::Address from, can::Address to, can::Frame &frame, std::vector<std::string> &, std::string &)
    {
        const typename MSG::Info info {motindex(args)};
        return MSG::Sender::form(frame, info, to, from);
    }

    template<typename INFO>
    std::string reqMotor(const INFO &i) { return "motor " + motorof(i.motorindex); }

    std::string repControlMode(const mp::Message_GET_CONTROL_MODE::ReplyInfo &r) { return effControlMode(r.controlmode) + ", motor " + motorof(r.motorindex); }
    std::string repCurrentLimit(const mp::Message_GET_CURRENT_LIMIT::ReplyInfo &r) { return effCurrentLimits(r.currents) + ", motor " + motorof(r.motorindex); }
    std::string repMotorConfig(const mp::Message_GET_MOTOR_CONFIG::ReplyInfo &r) { return effMotorConfig(r.config) + ", motor " + motorof(r.motorindex); }
    std::string repTemperatureLimit(const mp::Message_GET_TEMPERATURE_LIMIT::ReplyInfo &r) { return "hardware limit = " + std::to_string(r.hardwarelimit) + " [raw], motor " + motorof(r.motorindex); }
    template<typename REPLY>
    std::string repPID(const REPLY &r) { return effPID(r.pid) + ", motor " + motorof(r.motorindex); }
    std::string repPidDescriptor(const mp::Message_GET_PID::ReplyInfo &r) { return effPidDescriptor(r.descriptor) + ", motor " + motorof(r.motorindex); }
    std::string repMotorParam(const mp::Message_GET_MOTOR_PARAM::ReplyInfo &r) { return effMotorParam(r.descriptor) + ", motor " + motorof(r.motorindex); }
    std::string repGeneric(const mp::Message_GET::ReplyInfo &r) { return effGeneric(r.descriptor) + ", motor " + motorof(r.motorindex); }

    std::string reqPID(const mp::Message_GET_PID::Info &i) { return "type = " + nameof(pidtypes, i.type) + ", param = " + nameof(pidparams, i.param) + ", motor " + motorof(i.motorindex); }
    std::string reqMotorParam(const mp::Message_GET_MOTOR_PARAM::Info &i) { return "id = " + nameof(motorparamids, i.id) + ", motor " + motorof(i.motorindex); }
    std::string reqGeneric(const mp::Message_GET::Info &i) { return "id = " + nameof(genericids, i.id) + ", motor " + motorof(i.motorindex); }

    template<typename MSG, uint8_t REQSIZE, std::string (*REQ)(const typename MSG::Info &), std::string (*REP)(const typename MSG::ReplyInfo &)>
    bool describeGET(const can::Frame &frame, const Args &, Result &r)
    {
        if(frame.size <= REQSIZE)
        {
            typename MSG::Info info {};
            if(!MSG::Receiver::parse(info, frame)) { return false; }
            r.kind = "request";
            r.effective = REQ(info);
            r.tostring = info.to_string();
            return true;
        }
        typename MSG::ReplyInfo rep {};
        if(!MSG::Sender::parse(rep, frame)) { return false; }
        r.kind = "reply";
        r.effective = REP(rep);
        r.tostring = rep.to_string();
        r.who = "ReplyInfo::to_string() on the sender of the request";
        return true;
    }

    bool formGetPID(const Args &args, can::Address from, can::Address to, can::Frame &frame, std::vector<std::string> &, std::string &error)
    {
        mo::pid::Type t {mo::pid::Type::NONE};
        mo::pid::Param p {mo::pid::Param::NONE};
        if(!getname(args, "type", pidtypes, t, error) || !getname(args, "param", pidparams, p, error)) { return false; }
        const mp::Message_GET_PID::Info info {t, p, motindex(args)};
        return mp::Message_GET_PID::Sender::form(frame, info, to, from);
    }

    bool formGetMotorParam(const Args &args, can::Address from, can::Address to, can::Frame &frame, std::vector<std::string> &, std::string &error)
    {
        mpar::ID id {mpar::ID::NONE};
        if(!getname(args, "id", motorparamids, id, error)) { return false; }
        const mp::Message_GET_MOTOR_PARAM::Info info {id, motindex(args)};
        return mp::Message_GET_MOTOR_PARAM::Sender::form(frame, info, to, from);
    }

    bool formGetGeneric(const Args &args, can::Address from, can::Address to, can::Frame &frame, std::vector<std::string> &, std::string &error)
    {
        gen::ID id {gen::ID::NONE};
        if(!getname(args, "id", genericids, id, error)) { return false; }
        const mp::Message_GET::Info info {id, motindex(args)};
        return mp::Message_GET::Sender::form(frame, info, to, from);
    }

    // GET_FIRMWARE_VERSION: request [required protocol major, minor], reply [board, firmware major, minor, build, protocol major, minor, compatible]

    bool formGetFirmware(const Args &args, can::Address from, can::Address to, can::Frame &frame, std::vector<std::string> &, std::string &error)
    {
        long ma {0}, mi {0};
        if((args.has("major") && !getint(args, "major", 0, 255, ma, error)) || (args.has("minor") && !getint(args, "minor", 0, 255, mi, error))) { return false; }
        mp::Message_GET_FIRMWARE_VERSION::Info info {};
        info.requiredprotocol = can::versionOfCANPROTOCOL {static_cast<uint8_t>(ma), static_cast<uint8_t>(mi)};
        return mp::Message_GET_FIRMWARE_VERSION::Sender::form(frame, info, to, from);
    }

    bool describeGetFirmware(const can::Frame &frame, const Args &, Result &r)
    {
        if(frame.size <= 3)
        {
            mp::Message_GET_FIRMWARE_VERSION::Info info {};
            if(!mp::Message_GET_FIRMWARE_VERSION::Receiver::parse(info, frame)) { return false; }
            r.kind = "request";
            r.effective = "required CAN protocol = " + std::to_string(info.requiredprotocol.major) + "." + std::to_string(info.requiredprotocol.minor);
            return true;
        }
        mp::Message_GET_FIRMWARE_VERSION::ReplyInfo rep {};
        bool compatible {false};
        if(!mp::Message_GET_FIRMWARE_VERSION::Sender::parse(rep, compatible, frame)) { return false; }
        r.kind = "reply";
        r.effective = "board = " + nameof(boards, rep.board) + " (" + std::to_string(embot::core::tointegral(rep.board)) + ")" +
                      ", firmware = " + std::to_string(rep.firmware.major) + "." + std::to_string(rep.firmware.minor) + "." + std::to_string(rep.firmware.build) +
                      ", CAN protocol = " + std::to_string(rep.protocol.major) + "." + std::to_string(rep.protocol.minor) +
                      ", compatible = " + (compatible ? "yes" : "no");
        return true;
    }

    // ---------------------------------------------------------------------------------------------------------------
    // periodic TARGETS: four targets of the same type, target i is for the board w/ address i+1

    bool formTargets(const Args &args, can::Address from, can::Address, can::Frame &frame, std::vector<std::string> &warnings, std::string &error)
    {
        TargetType t {TargetType::RAW};
        if(!getname(args, "type", targettypes, t, error)) { return false; }
        pe::Message_TARGETS::Info info {from};
        const std::array<const char *, 4> names {"t1", "t2", "t3", "t4"};
        for(uint8_t i = 0; i < names.size(); i++)
        {
            float v {0};
            if(!getfloat(args, names[i], 0.0f, v, error)) { return false; }
            info.set(i, v, t);
            const float back = info.get(i, t);
            const float step = pe::Message_TARGETS::Info::transform(1, t) - pe::Message_TARGETS::Info::transform(0, t);
            if(std::fabs(back - v) >= std::fabs(step))
            {
                warnings.push_back(std::string("--") + names[i] + " = " + fmt(v) + " " + targetunit(t) + " is out of range: it becomes " + fmt(back) + " " + targetunit(t));
            }
        }
        return pe::Message_TARGETS::Sender::form(frame, info, from);
    }

    bool describeTargets(const can::Frame &frame, const Args &args, Result &r)
    {
        pe::Message_TARGETS::Info info {};
        if(!pe::Message_TARGETS::Receiver::parse(info, frame)) { return false; }
        TargetType t {TargetType::RAW};
        std::string err {};
        if(args.has("type")) { getname(args, "type", targettypes, t, err); }
        r.effective = "from " + std::to_string(info.canaddress) + ": ";
        for(uint8_t i = 0; i < pe::Message_TARGETS::Info::numberoftargets; i++)
        {
            r.effective += std::string((0 == i) ? "" : ", ") + "board " + std::to_string(i+1) + " = " + fmt(info.get(i, t)) + " " + targetunit(t);
        }
        if(TargetType::RAW == t)
        {
            r.effective += "   (use --type current|voltage|velocity|position to convert)";
        }
        r.tostring = info.to_string();
        return true;
    }

    // ---------------------------------------------------------------------------------------------------------------
    // periodic messages sent by the boards: FOC, STATUS, ADDITIONAL_STATUS (decode only)

    bool describeFOC(const can::Frame &frame, const Args &, Result &r)
    {
        pe::Message_FOC::Info info {};
        if(!pe::Message_FOC::Receiver::parse(info, frame)) { return false; }
        r.effective = "from " + std::to_string(info.canaddress) + ": current = " + fmt(info.getCurrent()) + " A, velocity = " + fmt(info.getVelocity()) +
                      " deg/s, position = " + fmt(info.getPosition()) + " deg";
        r.tostring = info.to_string();
        return true;
    }

    bool describeStatus(const can::Frame &frame, const Args &, Result &r)
    {
        pe::Message_STATUS::Info info {};
        if(!pe::Message_STATUS::Receiver::parse(info, frame)) { return false; }
        r.effective = "from " + std::to_string(info.canaddress) + ": mode = " + nameof(controlmodes, info.getControlMode()) + " (" + hex(info.controlmode, 2) + ")" +
                      ", quadencoderstate = " + hex(info.quadencoderstate, 2) + ", pwm = " + fmt(info.getPWM()) + " %" +
                      ", motorfaultstate = " + hex(info.motorfaultstate, 8);
        r.tostring = info.to_string();
        return true;
    }

    bool describeAdditionalStatus(const can::Frame &frame, const Args &, Result &r)
    {
        pe::Message_ADDITIONAL_STATUS::Info info {};
        if(!pe::Message_ADDITIONAL_STATUS::Receiver::parse(info, frame)) { return false; }
        r.effective = "from " + std::to_string(info.canaddress) + ": temperature = " + std::to_string(info.temperature) + " [raw]" +
                      ", tbd = " + hex(info.tbd[0], 2) + " " + hex(info.tbd[1], 2);
        r.tostring = info.to_string();
        return true;
    }

    // ---------------------------------------------------------------------------------------------------------------
    // the registry of the managed messages

    const std::vector<Entry> & registry()
    {
        using CMD = mp::CMD;
        using PCMD = pe::CMD;
        constexpr can::Clas POL {can::Clas::pollingMotorControl};
        constexpr can::Clas PER {can::Clas::periodicMotorControl};
        auto v = [](CMD c) { return embot::core::tointegral(c); };
        auto w = [](PCMD c) { return embot::core::tointegral(c); };

        static const std::string modes = listof(controlmodes);
        static const std::string ptypes = listof(pidtypes);
        static const std::string pparams = listof(pidparams);
        static const std::string mpids = listof(motorparamids);
        static const std::string gids = listof(genericids);
        static const std::string ttypes = listof(targettypes);

        static const std::vector<Entry> r {
            // polling: SET
            {POL, "SET_CONTROL_MODE", v(CMD::SET_CONTROL_MODE),
                { {"mode", modes.c_str(), "", nullptr} },
                formControlMode, describeControlMode, ""},
            {POL, "SET_CURRENT_LIMIT", v(CMD::SET_CURRENT_LIMIT),
                { {"nominal", "float", "A", nullptr}, {"peak", "float", "A", nullptr}, {"overload", "float", "A", nullptr} },
                formCurrentLimit, describeCurrentLimit, ""},
            {POL, "SET_POS_PID", v(CMD::SET_POS_PID),
                pidgainparams(mo::PIDtype::POS),
                formPID<mp::Message_SET_POS_PID, mo::PIDtype::POS>, describePID<mp::Message_SET_POS_PID>, ""},
            {POL, "SET_CURRENT_PID", v(CMD::SET_CURRENT_PID),
                pidgainparams(mo::PIDtype::CURR),
                formPID<mp::Message_SET_CURRENT_PID, mo::PIDtype::CURR>, describePID<mp::Message_SET_CURRENT_PID>, ""},
            {POL, "SET_VELOCITY_PID", v(CMD::SET_VELOCITY_PID),
                pidgainparams(mo::PIDtype::VEL),
                formPID<mp::Message_SET_VELOCITY_PID, mo::PIDtype::VEL>, describePID<mp::Message_SET_VELOCITY_PID>, ""},
            {POL, "SET_MOTOR_CONFIG", v(CMD::SET_MOTOR_CONFIG),
                { {"flags", "list|int", "encoder,hall,tsens,index,speedenc,verbose", nullptr}, {"resolution", "int", "", nullptr},
                  {"indexoffset", "int", "", nullptr}, {"poles", "int", "number of poles", nullptr}, {"tolerance", "int", "", nullptr} },
                formMotorConfig, describeMotorConfig, ""},
            {POL, "SET_TEMPERATURE_LIMIT", v(CMD::SET_TEMPERATURE_LIMIT),
                { {"limit", "int", "raw, it depends on the sensor (PT100, PT1000)", nullptr} },
                formTemperatureLimit, describeTemperatureLimit, ""},
            {POL, "SET_MOTOR_PARAM", v(CMD::SET_MOTOR_PARAM),
                { {"id", mpids.c_str(), "", nullptr}, {"kbemf", "float", "? (w/ --id BEMF)", "-"}, {"offset", "int", "deg (w/ --id HALL)", "-"},
                  {"swap", "none|bc", "w/ --id HALL", "none"}, {"vmax", "float", "V (w/ --id ELECTR_VMAX)", "-"}, {"data", "\"6 bytes in hex\"", "w/ --id GENERIC", "zeros"} },
                formMotorParam, describeMotorParam, "the values depend on --id: BEMF needs --kbemf, HALL needs --offset (and --swap), ELECTR_VMAX needs --vmax, GENERIC takes --data"},
            {POL, "SET", v(CMD::SET),
                { {"id", gids.c_str(), "", nullptr}, {"position", "float", "deg (w/ --id TargetPOS)", "-"}, {"withvelocity", "float", "deg/s, sent as float16 (w/ --id TargetPOS)", "0"},
                  {"data", "\"6 bytes in hex\"", "w/ --id GENERIC", "zeros"} },
                formGeneric, describeGeneric, "the values depend on --id: TargetPOS needs --position (and --withvelocity), GENERIC takes --data"},
            {POL, "SET_PID", v(CMD::SET_PID),
                { {"type", ptypes.c_str(), "", nullptr}, {"param", pparams.c_str(), "", nullptr}, {"value", "float", "transported as float32", "0"} },
                formSetPID, describeSetPID, "the value is transported as float32, so it does not lose resolution. LOCK and UNLOCK do not use --value"},
            // polling: GET (request and reply)
            {POL, "GET_CONTROL_MODE", v(CMD::GET_CONTROL_MODE), {},
                formGETmotor<mp::Message_GET_CONTROL_MODE>,
                describeGET<mp::Message_GET_CONTROL_MODE, 1, reqMotor<mp::Message_GET_CONTROL_MODE::Info>, repControlMode>, ""},
            {POL, "GET_CURRENT_LIMIT", v(CMD::GET_CURRENT_LIMIT), {},
                formGETmotor<mp::Message_GET_CURRENT_LIMIT>,
                describeGET<mp::Message_GET_CURRENT_LIMIT, 1, reqMotor<mp::Message_GET_CURRENT_LIMIT::Info>, repCurrentLimit>, ""},
            {POL, "GET_MOTOR_CONFIG", v(CMD::GET_MOTOR_CONFIG), {},
                formGETmotor<mp::Message_GET_MOTOR_CONFIG>,
                describeGET<mp::Message_GET_MOTOR_CONFIG, 1, reqMotor<mp::Message_GET_MOTOR_CONFIG::Info>, repMotorConfig>, ""},
            {POL, "GET_TEMPERATURE_LIMIT", v(CMD::GET_TEMPERATURE_LIMIT), {},
                formGETmotor<mp::Message_GET_TEMPERATURE_LIMIT>,
                describeGET<mp::Message_GET_TEMPERATURE_LIMIT, 1, reqMotor<mp::Message_GET_TEMPERATURE_LIMIT::Info>, repTemperatureLimit>, ""},
            {POL, "GET_POS_PID", v(CMD::GET_POS_PID), {},
                formGETmotor<mp::Message_GET_POS_PID>,
                describeGET<mp::Message_GET_POS_PID, 1, reqMotor<mp::Message_GET_POS_PID::Info>, repPID<mp::Message_GET_POS_PID::ReplyInfo>>, ""},
            {POL, "GET_CURRENT_PID", v(CMD::GET_CURRENT_PID), {},
                formGETmotor<mp::Message_GET_CURRENT_PID>,
                describeGET<mp::Message_GET_CURRENT_PID, 1, reqMotor<mp::Message_GET_CURRENT_PID::Info>, repPID<mp::Message_GET_CURRENT_PID::ReplyInfo>>, ""},
            {POL, "GET_VELOCITY_PID", v(CMD::GET_VELOCITY_PID), {},
                formGETmotor<mp::Message_GET_VELOCITY_PID>,
                describeGET<mp::Message_GET_VELOCITY_PID, 1, reqMotor<mp::Message_GET_VELOCITY_PID::Info>, repPID<mp::Message_GET_VELOCITY_PID::ReplyInfo>>, ""},
            {POL, "GET_PID", v(CMD::GET_PID),
                { {"type", ptypes.c_str(), "", nullptr}, {"param", pparams.c_str(), "", nullptr} },
                formGetPID, describeGET<mp::Message_GET_PID, 3, reqPID, repPidDescriptor>, ""},
            {POL, "GET_MOTOR_PARAM", v(CMD::GET_MOTOR_PARAM),
                { {"id", mpids.c_str(), "", nullptr} },
                formGetMotorParam, describeGET<mp::Message_GET_MOTOR_PARAM, 2, reqMotorParam, repMotorParam>, ""},
            {POL, "GET", v(CMD::GET),
                { {"id", gids.c_str(), "", nullptr} },
                formGetGeneric, describeGET<mp::Message_GET, 2, reqGeneric, repGeneric>, ""},
            {POL, "GET_FIRMWARE_VERSION", v(CMD::GET_FIRMWARE_VERSION),
                { {"major", "int", "required CAN protocol", "0"}, {"minor", "int", "required CAN protocol", "0"} },
                formGetFirmware, describeGetFirmware, ""},
            // periodic
            {PER, "TARGETS", w(PCMD::TARGETS),
                { {"type", ttypes.c_str(), "it must match the control mode of the boards", nullptr},
                  {"t1", "float", "A|%|deg/s|deg, board 1", "0"}, {"t2", "float", "board 2", "0"}, {"t3", "float", "board 3", "0"}, {"t4", "float", "board 4", "0"} },
                formTargets, describeTargets,
                "alias EMSTO2FOC_DESIRED_CURRENT. broadcast: --tN is for the board w/ address N. type: current [A] (Current), voltage [%] (OpenLoop), velocity [deg/s] (SpeedVoltage), position [deg] (Position). in --decode, --type converts the values"},
            {PER, "FOC", w(PCMD::FOC), {}, nullptr, describeFOC, "sent by the boards: use --decode \"..\" --id 0x1<address>0"},
            {PER, "STATUS", w(PCMD::STATUS), {}, nullptr, describeStatus, "sent by the boards: use --decode \"..\" --id 0x1<address>3"},
            {PER, "ADDITIONAL_STATUS", w(PCMD::ADDITIONAL_STATUS), {}, nullptr, describeAdditionalStatus, "sent by the boards: use --decode \"..\" --id 0x1<address>C"}
        };
        return r;
    }

    // the aliases of the names of the messages
    std::string canonical(const std::string &cmd)
    {
        return ("EMSTO2FOC_DESIRED_CURRENT" == cmd) ? "TARGETS" : cmd;
    }

    const Entry * find(can::Clas clas, const std::string &cmd)
    {
        for(const auto &e : registry())
        {
            if((clas == e.clas) && (canonical(cmd) == e.cmd)) { return &e; }
        }
        return nullptr;
    }

    const Entry * find(can::Clas clas, uint8_t cmdvalue)
    {
        for(const auto &e : registry())
        {
            if((clas == e.clas) && (cmdvalue == e.cmdvalue)) { return &e; }
        }
        return nullptr;
    }

    // ---------------------------------------------------------------------------------------------------------------
    // printing

    void printlist()
    {
        std::printf("canpayloadof forms the CAN frame of an iCub CAN message from its values, and decodes it\n\n");
        std::printf("usage:\n");
        std::printf("  canpayloadof --cls <class> --cmd <message>                     it tells which values the message needs\n");
        std::printf("  canpayloadof --cls <class> --cmd <message> --<value> ...       it prints the payload and the effective values\n");
        std::printf("  canpayloadof --decode \"65 00 70 00 10 00 20 0C\" [--id 0x001]   it decodes a frame (w/out --id: class pollingMotorControl)\n");
        std::printf("  (--msg is an alias of --cmd, --cls is pollingMotorControl if omitted)\n\n");
        std::printf("managed messages:\n");
        for(const auto &e : registry())
        {
            std::printf("  --cls %-20s --cmd %-22s %s\n", clsname(e.clas).c_str(), e.cmd, (nullptr == e.former) ? "(decode only)" : "");
        }
    }

    void printneeds(const Entry &e)
    {
        if(nullptr == e.former)
        {
            std::printf("--cmd %s is decode only: %s\n", e.cmd, e.note);
            return;
        }
        std::string mand {}, opt {};
        auto add = [](std::string &s, const Param &p, bool withdefault)
        {
            // a default of "-" means: needed only in some cases (see the note)
            const bool showdefault = withdefault && (std::string("-") != p.defval);
            s += (s.empty() ? "" : " ") + p.usage() + (showdefault ? std::string(" (default ") + p.defval + ")" : std::string {});
        };
        for(const auto &p : e.params) { p.mandatory() ? add(mand, p, false) : add(opt, p, true); }
        for(const auto &p : commonparams(e.clas)) { add(opt, p, true); }
        std::printf("--cmd %s needs: %s\n", e.cmd, mand.empty() ? "nothing" : mand.c_str());
        std::printf("  optional: %s\n", opt.c_str());
        if(0 != e.note[0]) { std::printf("  note: %s\n", e.note); }
    }

    void printframe(const Entry &e, const can::Frame &frame, bool idknown, const Args &args)
    {
        Result r {};
        const bool ok = e.describer(frame, args, r);
        const std::string kind = r.kind.empty() ? "" : " (" + r.kind + ")";
        std::printf("%s%s: payload = [%s]\n", e.cmd, kind.c_str(), tohex(frame.data, frame.size).c_str());
        if(!ok)
        {
            std::printf("  embot cannot parse it\n");
            return;
        }
        std::printf("  corresponding to %s\n", r.effective.c_str());
        if(idknown)
        {
            if(e.polling())
            {
                std::printf("  frame: id = 0x%03X (class %s, from %u to %u), size = %u\n", static_cast<unsigned>(frame.id), clsname(e.clas).c_str(),
                            static_cast<unsigned>(can::frame2sender(frame)), static_cast<unsigned>(can::frame2destination(frame)), static_cast<unsigned>(frame.size));
            }
            else
            {
                std::printf("  frame: id = 0x%03X (class %s, from %u, broadcast), size = %u\n", static_cast<unsigned>(frame.id), clsname(e.clas).c_str(),
                            static_cast<unsigned>(can::frame2sender(frame)), static_cast<unsigned>(frame.size));
            }
        }
        if(!r.tostring.empty())
        {
            const std::string who = r.who.empty() ? "Info::to_string() on the receiver" : r.who;
            std::printf("  %s: %s\n", who.c_str(), r.tostring.c_str());
        }
    }

    int decode(const Args &args)
    {
        std::vector<uint8_t> bytes {};
        std::string error {};
        if(!tobytes(args.get("decode"), 8, bytes, error) || bytes.empty())
        {
            std::fprintf(stderr, "error: --decode needs from 1 to 8 bytes in hex. %s\n", error.c_str());
            return 1;
        }
        can::Frame frame {};
        frame.size = static_cast<uint8_t>(bytes.size());
        std::copy(bytes.begin(), bytes.end(), frame.data);

        bool idknown {false};
        can::Clas clas {can::Clas::pollingMotorControl};
        if(args.has("id"))
        {
            long id {0};
            if(!getint(args, "id", 0, 0x7FF, id, error)) { std::fprintf(stderr, "error: %s\n", error.c_str()); return 1; }
            frame.id = static_cast<uint32_t>(id);
            clas = can::frame2clas(frame);
            idknown = true;
        }
        else if(args.has("cls") && !lookup(classes, args.get("cls"), clas))
        {
            std::fprintf(stderr, "error: unknown --cls %s\n", args.get("cls").c_str());
            return 1;
        }

        const Entry *e {nullptr};
        if(can::Clas::pollingMotorControl == clas)
        {
            e = find(clas, static_cast<uint8_t>(bytes[0] & 0x7F));
        }
        else if(idknown)
        {
            e = find(clas, static_cast<uint8_t>(frame.id & 0x0F));
        }
        else if(args.has("cmd"))
        {   // periodic w/out id: we build it w/ --from and --cmd
            e = find(clas, args.get("cmd"));
            long from {0};
            if(args.has("from")) { toint(args.get("from"), 0, 15, from); }
            if(nullptr != e) { frame.id = 0x100 | (static_cast<uint32_t>(from) << 4) | e->cmdvalue; idknown = true; }
        }

        if(nullptr == e)
        {
            std::fprintf(stderr, "error: the frame is not of a managed message of class %s (for periodic messages use --id)\n", clsname(clas).c_str());
            return 1;
        }
        printframe(*e, frame, idknown, args);
        return 0;
    }

} // namespace

int main(int argc, char *argv[])
{
    const Args args {argc, argv};
    for(const auto &er : args.errors) { std::fprintf(stderr, "error: %s\n", er.c_str()); }
    if(!args.errors.empty()) { return 1; }

    if(args.has("decode")) { return decode(args); }

    can::Clas clas {can::Clas::pollingMotorControl};
    if(args.has("cls") && !lookup(classes, args.get("cls"), clas))
    {
        std::fprintf(stderr, "error: unknown --cls %s. use %s\n", args.get("cls").c_str(), listof(classes).c_str());
        return 1;
    }

    if(!args.has("cmd") || args.has("help") || args.has("list"))
    {
        printlist();
        return (args.has("help") || args.has("list")) ? 0 : 1;
    }

    const Entry *e = find(clas, args.get("cmd"));
    if(nullptr == e)
    {   // maybe the user forgot --cls periodicMotorControl
        const Entry *o = find((can::Clas::pollingMotorControl == clas) ? can::Clas::periodicMotorControl : can::Clas::pollingMotorControl, args.get("cmd"));
        if(nullptr != o)
        {
            std::fprintf(stderr, "error: --cmd %s is of --cls %s\n", args.get("cmd").c_str(), clsname(o->clas).c_str());
            return 1;
        }
        std::fprintf(stderr, "error: --cls %s --cmd %s is not managed (yet)\n\n", clsname(clas).c_str(), args.get("cmd").c_str());
        printlist();
        return 1;
    }

    // unknown options
    std::set<std::string> known {"cls", "cmd"};
    for(const auto &p : e->params) { known.insert(p.name); }
    for(const auto &p : commonparams(e->clas)) { known.insert(p.name); }
    for(const auto &n : args.names())
    {
        if(0 == known.count(n)) { std::fprintf(stderr, "error: --%s is not a value of %s\n", n.c_str(), e->cmd); return 1; }
    }

    if(nullptr == e->former)
    {
        printneeds(*e);
        return 0;
    }

    // if the mandatory values are missing: tell what is needed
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
        std::fprintf(stderr, "error: %s\n", error.empty() ? "embot cannot form the frame" : error.c_str());
        return 1;
    }

    printframe(*e, frame, true, args);
    for(const auto &w : warnings) { std::printf("  warning: %s\n", w.c_str()); }
    return 0;
}
