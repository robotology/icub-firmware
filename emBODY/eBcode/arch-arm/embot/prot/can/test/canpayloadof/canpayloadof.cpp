/*
 * Copyright (C) 2026 MESH - Istituto Italiano di Tecnologia
 * Author:  Marco Accame
 * email:   marco.accame@iit.it
*/

// canpayloadof.cpp
// A command line tool that forms the CAN frame of an iCub motor CAN message from human values (floats in SI units)
// using the very same embot::prot::can classes that run on the boards:
// - the frame is formed with MSG::Sender::form(),
// - the effective values are obtained by parsing the frame back with MSG::Receiver::parse() (or, for the reply
//   of a GET, with MSG::Sender::parse()), so they are exactly the values that a board running embot::prot::can uses,
// - the line printed by Info::to_string() (or ReplyInfo::to_string()) is the one a board would print.
// It can also decode a frame: --decode "65 00 70 00 10 00 20 0C" [--id 0x001].
//
// What it takes from embot, so that it follows the code:
// - the names of control modes, PID types and params, IDs of SET_MOTOR_PARAM and SET, boards: from the converters of embot,
// - the values of each ID of SET_MOTOR_PARAM and SET: from the tables of fields of embot (motorparam::fields(), generic::fields()),
// - the units of the PID gains: from PID::unit().
//
// A message is an Entry of registry(): its values (Param), possibly organised in variants chosen by a selector
// (e.g. --id of SET_MOTOR_PARAM), a former, a describer and a note.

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
#include <cstring>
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
namespace mpar = embot::prot::can::motor::motorparam;
namespace gen = embot::prot::can::motor::generic;
namespace bas = embot::prot::can::motor::basic;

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

        // used to build the examples
        explicit Args(const std::map<std::string, std::string> &v) : values(v) {}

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

    // independent of the size of long (it is 32 bits on windows)
    bool touint32(const std::string &s, uint32_t &v)
    {
        if(s.empty() || ('-' == s[0])) { return false; }
        char *end {nullptr};
        errno = 0;
        const unsigned long long u = std::strtoull(s.c_str(), &end, 0);
        if((0 != errno) || (nullptr == end) || ('\0' != *end) || (u > 0xFFFFFFFFULL)) { return false; }
        v = static_cast<uint32_t>(u);
        return true;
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
        std::snprintf(b, sizeof(b), "%.7g", static_cast<double>(v));
        return b;
    }

    // it parses up to maxn bytes in hex separated by spaces (e.g. "01 02 0a")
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

    std::vector<std::string> split(const std::string &s, char sep)
    {
        std::vector<std::string> r {};
        std::stringstream ss {s};
        std::string item {};
        while(std::getline(ss, item, sep)) { r.push_back(item); }
        return r;
    }

    std::string join(const std::vector<std::string> &v, const std::string &sep)
    {
        std::string r {};
        for(const auto &s : v) { r += (r.empty() ? "" : sep) + s; }
        return r;
    }

    // ---------------------------------------------------------------------------------------------------------------
    // the names of the values of an enum. they are built w/ the converters of embot, so that they follow the code

    template<typename E>
    using Names = std::vector<std::pair<std::string, E>>;

    template<typename E>
    bool lookup(const Names<E> &names, const std::string &s, E &e)
    {
        for(const auto &n : names)
        {
            if(lower(n.first) == lower(s)) { e = n.second; return true; }
        }
        return false;
    }

    template<typename E>
    std::string nameof(const Names<E> &names, E e)
    {
        for(const auto &n : names)
        {
            if(n.second == e) { return n.first; }
        }
        return "unknown";
    }

    template<typename E>
    std::string listof(const Names<E> &names)
    {
        std::vector<std::string> v {};
        for(const auto &n : names) { v.push_back(n.first); }
        return join(v, "|");
    }

    // embot gives some names w/ the prefix ID::
    std::string bare(std::string s)
    {
        return (0 == s.compare(0, 4, "ID::")) ? s.substr(4) : s;
    }

    const Names<mo::ControlMode> & controlmodes()
    {   // all the values of uint8_t which embot converts into a valid control mode
        static const Names<mo::ControlMode> n = []()
        {
            Names<mo::ControlMode> r {};
            for(unsigned v = 0; v < 256; v++)
            {
                const mo::ControlMode cm = mo::Converter::convert(static_cast<uint8_t>(v));
                if(mo::ControlMode::none != cm) { r.emplace_back(mo::Converter::tostring(cm), cm); }
            }
            return r;
        }();
        return n;
    }

    const Names<mo::pid::Type> & pidtypes()
    {
        static const Names<mo::pid::Type> n = []()
        {
            Names<mo::pid::Type> r {};
            for(size_t i = 0; i < mo::pid::TypeNumberOf; i++)
            {
                const auto t = static_cast<mo::pid::Type>(i);
                r.emplace_back(mo::pid::Converter::to_string(t), t);
            }
            return r;
        }();
        return n;
    }

    const Names<mo::pid::Param> & pidparams()
    {
        static const Names<mo::pid::Param> n = []()
        {
            Names<mo::pid::Param> r {};
            for(size_t i = 0; i < mo::pid::ParamNumberOf; i++)
            {
                const auto p = static_cast<mo::pid::Param>(i);
                r.emplace_back(mo::pid::Converter::to_string(p), p);
            }
            return r;
        }();
        return n;
    }

    const Names<mpar::ID> & motorparamids()
    {
        static const Names<mpar::ID> n = []()
        {
            Names<mpar::ID> r {};
            for(size_t i = 0; i < mpar::IDnumberOf; i++)
            {
                const auto id = mpar::toID(static_cast<uint8_t>(i));
                r.emplace_back(bare(mpar::Converter::to_string(id)), id);
            }
            return r;
        }();
        return n;
    }

    const Names<gen::ID> & genericids()
    {
        static const Names<gen::ID> n = []()
        {
            Names<gen::ID> r {};
            for(size_t i = 0; i < gen::IDnumberOf; i++)
            {
                const auto id = gen::toID(static_cast<uint8_t>(i));
                r.emplace_back(bare(gen::Converter::to_string(id)), id);
            }
            return r;
        }();
        return n;
    }

    // embot has no names for the types of the targets: they are here, in the order of Message_TARGETS::Info::Type
    using TargetType = pe::Message_TARGETS::Info::Type;
    const Names<TargetType> & targettypes()
    {
        static const Names<TargetType> n {
            {"raw", TargetType::RAW}, {"current", TargetType::CURRENT}, {"voltage", TargetType::VOLTAGE},
            {"velocity", TargetType::VELOCITY}, {"position", TargetType::POSITION}
        };
        return n;
    }

    const Names<can::Clas> & classes()
    {
        static const Names<can::Clas> n {
            {"pollingMotorControl", can::Clas::pollingMotorControl}, {"periodicMotorControl", can::Clas::periodicMotorControl}
        };
        return n;
    }

    std::string clsname(can::Clas c) { return nameof(classes(), c); }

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
    // description of a message: its values, possibly organised in variants chosen by a selector

    struct Param
    {
        std::string name {};
        std::string type {};
        std::string unit {};
        bool mandatory {false};
        std::string defval {};      // shown in the help if not empty
        std::string example {};     // the value used in the example. empty: not used

        Param(const std::string &n, const std::string &t, const std::string &u, bool m, const std::string &d, const std::string &e)
            : name(n), type(t), unit(u), mandatory(m), defval(d), example(e) {}

        std::string usage() const
        {
            std::string r = "--" + name + " " + type + (unit.empty() ? std::string {} : " [" + unit + "]");
            if(!mandatory)
            {
                r = "[" + r + (defval.empty() ? std::string {} : " (default " + defval + ")") + "]";
            }
            return r;
        }
    };

    // a variant: the values used w/ some values of the selector
    struct Variant
    {
        std::vector<std::string> keys {};   // the values of the selector
        std::vector<Param> params {};
        Variant(const std::vector<std::string> &k, const std::vector<Param> &p) : keys(k), params(p) {}
    };

    struct Spec
    {
        std::vector<Param> params {};       // the values used always
        std::string selector {};            // the option which chooses the variant (e.g. "id"). empty: no variants
        std::vector<Variant> variants {};
        std::string examplekey {};          // the variant used in the example

        Spec() = default;
        explicit Spec(const std::vector<Param> &p) : params(p) {}
        Spec(const std::vector<Param> &p, const std::string &s, const std::vector<Variant> &v, const std::string &e)
            : params(p), selector(s), variants(v), examplekey(e) {}

        bool hasvalues() const { return !params.empty() || !selector.empty(); }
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
        std::string cmd {};
        uint8_t cmdvalue {0};
        Spec spec {};
        Former former {nullptr};
        Describer describer {nullptr};
        std::string note {};

        Entry(can::Clas cl, const std::string &cm, uint8_t cv, const Spec &sp, Former fo, Describer de, const std::string &no)
            : clas(cl), cmd(cm), cmdvalue(cv), spec(sp), former(fo), describer(de), note(no) {}

        bool polling() const { return can::Clas::pollingMotorControl == clas; }
    };

    // the options of the frame, which do not belong to the message
    const std::vector<Param> & frameoptions(can::Clas c)
    {
        static const std::vector<Param> polling {
            {"motor", "0|1", "", false, "0", ""},
            {"from", "0..15", "", false, "0", ""},
            {"to", "0..15", "", false, "1", ""}
        };
        static const std::vector<Param> periodic {
            {"from", "0..15", "", false, "0", ""}
        };
        return (can::Clas::pollingMotorControl == c) ? polling : periodic;
    }

    // it finds the variant of a value of the selector
    const Variant * findvariant(const Spec &sp, const std::string &key, std::string &canonical)
    {
        for(const auto &v : sp.variants)
        {
            for(const auto &k : v.keys)
            {
                if(lower(k) == lower(key)) { canonical = k; return &v; }
            }
        }
        return nullptr;
    }

    std::vector<std::string> allkeys(const Spec &sp)
    {
        std::vector<std::string> r {};
        for(const auto &v : sp.variants) { r.insert(r.end(), v.keys.begin(), v.keys.end()); }
        return r;
    }

    // ---------------------------------------------------------------------------------------------------------------
    // reading of the values

    mo::MotIndex motindex(const Args &args)
    {
        long m {0};
        toint(args.has("motor") ? args.get("motor") : "0", 0, 1, m);
        return (0 == m) ? mo::MotIndex::one : mo::MotIndex::two;
    }

    std::string motorof(mo::MotIndex m) { return (mo::MotIndex::one == m) ? "0" : "1"; }

    // the presence of the mandatory values is verified by main() w/ the Spec, hence here an absent value gives defval
    bool getfloat(const Args &args, const std::string &name, float defval, float &v, std::string &error)
    {
        if(!args.has(name)) { v = defval; return true; }
        if(!tofloat(args.get(name), v))
        {
            error = "--" + name + " needs a float, not '" + args.get(name) + "'";
            return false;
        }
        return true;
    }

    bool getint(const Args &args, const std::string &name, long min, long max, long defval, long &v, std::string &error)
    {
        if(!args.has(name)) { v = defval; return true; }
        if(!toint(args.get(name), min, max, v))
        {
            error = "--" + name + " needs an integer in [" + std::to_string(min) + ", " + std::to_string(max) + "], not '" + args.get(name) + "'";
            return false;
        }
        return true;
    }

    template<typename E>
    bool getname(const Args &args, const std::string &name, const Names<E> &names, E &e, std::string &error)
    {
        if(!lookup(names, args.get(name), e))
        {
            error = "--" + name + " needs one of " + listof(names) + ", not '" + args.get(name) + "'";
            return false;
        }
        return true;
    }

    // it adds a warning if the value transported is farther than one step from the asked one
    void checkstep(std::vector<std::string> &warnings, const std::string &name, float asked, float back, float step, const std::string &unit)
    {
        if(std::fabs(back - asked) >= std::fabs(step))
        {
            warnings.push_back("--" + name + " = " + fmt(asked) + " " + unit + " is out of range: it becomes " + fmt(back) + " " + unit);
        }
    }

    // ---------------------------------------------------------------------------------------------------------------
    // the values described by the tables of fields of embot (SET_MOTOR_PARAM, SET and the replies of their GET)

    std::vector<Param> paramsof(const bas::Fields &fs)
    {   // f32 and i16 are mandatory. f16, an enum, and the raw bytes have a default
        std::vector<Param> r {};
        for(const auto &f : fs)
        {
            const std::string unit = f.unit;
            switch(f.type)
            {
                case bas::FieldType::f32:   { r.emplace_back(f.name, "float", unit, true, "", "1.5"); } break;
                case bas::FieldType::i16:   { r.emplace_back(f.name, "int", unit, true, "", "-30"); } break;
                case bas::FieldType::f16:   { r.emplace_back(f.name, "float", unit + (unit.empty() ? "" : ", ") + "sent as float16", false, "0", "10"); } break;
                case bas::FieldType::u8:
                {
                    const auto ch = split(f.choices, '|');
                    if(ch.empty()) { r.emplace_back(f.name, "int", unit, false, "0", "1"); }
                    else { r.emplace_back(f.name, f.choices, unit, false, ch.front(), ch.back()); }
                } break;
                case bas::FieldType::bytes: { r.emplace_back(f.name, "\"" + std::to_string(f.size) + " bytes in hex\"", unit, false, "zeros", "01 02 03"); } break;
                default: {} break;
            }
        }
        return r;
    }

    // it fills the 6 bytes of DATA from the values
    bool formfields(const Args &args, const bas::Fields &fs, uint8_t data[6], std::vector<std::string> &warnings, std::string &error)
    {
        std::memset(data, 0, 6);
        for(const auto &f : fs)
        {
            const std::string name = f.name;
            switch(f.type)
            {
                case bas::FieldType::f32:
                {
                    float v {0};
                    if(!getfloat(args, name, 0.0f, v, error)) { return false; }
                    std::memcpy(&data[f.offset], &v, 4);
                } break;
                case bas::FieldType::f16:
                {
                    float v {0};
                    if(!getfloat(args, name, 0.0f, v, error)) { return false; }
                    const _Float16 h = static_cast<_Float16>(v);
                    std::memcpy(&data[f.offset], &h, 2);
                    if(static_cast<float>(h) != v)
                    {
                        warnings.push_back("--" + name + " = " + fmt(v) + " is transported as float16: it becomes " + fmt(static_cast<float>(h)));
                    }
                } break;
                case bas::FieldType::i16:
                {
                    long v {0};
                    if(!getint(args, name, -32768, 32767, 0, v, error)) { return false; }
                    const int16_t i = static_cast<int16_t>(v);
                    std::memcpy(&data[f.offset], &i, 2);
                } break;
                case bas::FieldType::u8:
                {
                    const auto ch = split(f.choices, '|');
                    long v {0};
                    if(!ch.empty() && args.has(name))
                    {
                        const auto it = std::find_if(ch.begin(), ch.end(), [&](const std::string &c) { return lower(c) == lower(args.get(name)); });
                        if(ch.end() == it) { error = "--" + name + " needs one of " + f.choices + ", not '" + args.get(name) + "'"; return false; }
                        v = static_cast<long>(it - ch.begin());
                    }
                    else if(!getint(args, name, 0, 255, 0, v, error)) { return false; }
                    data[f.offset] = static_cast<uint8_t>(v);
                } break;
                case bas::FieldType::bytes:
                {
                    std::vector<uint8_t> b {};
                    if(!tobytes(args.get(name), f.size, b, error)) { error = "--" + name + ": " + error; return false; }
                    std::copy(b.begin(), b.end(), &data[f.offset]);
                } break;
                default: {} break;
            }
        }
        return true;
    }

    // it gives the values of the 6 bytes of DATA
    std::string efffields(const bas::Fields &fs, const uint8_t *data)
    {
        std::vector<std::string> r {};
        for(const auto &f : fs)
        {
            // an undocumented unit ("?") is printed as [?] 
            const std::string u = f.unit;
            const std::string unit = u.empty() ? std::string {} : (("?" == u) ? " [?]" : " " + u);
            std::string v {};
            switch(f.type)
            {
                case bas::FieldType::f32:   { float x {0}; std::memcpy(&x, &data[f.offset], 4); v = fmt(x) + unit; } break;
                case bas::FieldType::f16:   { _Float16 h {}; std::memcpy(&h, &data[f.offset], 2); v = fmt(static_cast<float>(h)) + unit; } break;
                case bas::FieldType::i16:   { int16_t i {0}; std::memcpy(&i, &data[f.offset], 2); v = std::to_string(i) + unit; } break;
                case bas::FieldType::u8:
                {
                    const auto ch = split(f.choices, '|');
                    const uint8_t u = data[f.offset];
                    v = (u < ch.size()) ? ch[u] : std::to_string(u);
                } break;
                case bas::FieldType::bytes: { v = "[" + tohex(&data[f.offset], f.size) + "]"; } break;
                default: {} break;
            }
            r.push_back(std::string(f.name) + " = " + v);
        }
        return join(r, ", ");
    }

    // the variants of a selector whose values are described by the tables of fields of embot
    template<typename ID>
    std::vector<Variant> fieldvariants(const Names<ID> &ids, bas::Fields (*fieldsof)(ID))
    {
        std::vector<Variant> r {};
        for(const auto &id : ids) { r.emplace_back(std::vector<std::string> {id.first}, paramsof(fieldsof(id.second))); }
        return r;
    }

    // ---------------------------------------------------------------------------------------------------------------
    // PID messages w/ int16_t gains: SET_CURRENT_PID, SET_VELOCITY_PID, SET_POS_PID and the replies of their GET

    Spec pidgains(mo::PIDtype t, const char *ep, const char *ei, const char *ed)
    {
        using G = mo::PID::Gain;
        return Spec {{
            {"kp", "float", mo::PID::unit(t, G::P), true, "", ep},
            {"ki", "float", mo::PID::unit(t, G::I), true, "", ei},
            {"kd", "float", mo::PID::unit(t, G::D), true, "", ed},
            {"ks", "0..15", "", false, "auto", ""}
        }};
    }

    std::string effPID(const mo::PID &pid)
    {
        using G = mo::PID::Gain;
        return std::string("kp = ") + fmt(pid.get(G::P)) + " " + mo::PID::unit(pid.type, G::P) +
               ", ki = " + fmt(pid.get(G::I)) + " " + mo::PID::unit(pid.type, G::I) +
               ", kd = " + fmt(pid.get(G::D)) + " " + mo::PID::unit(pid.type, G::D) +
               "   (ks = " + std::to_string(pid.ks) + ")";
    }

    template<typename MSG, mo::PIDtype T>
    bool formPID(const Args &args, can::Address from, can::Address to, can::Frame &frame, std::vector<std::string> &warnings, std::string &error)
    {
        float p {0}, i {0}, d {0};
        if(!getfloat(args, "kp", 0.0f, p, error) || !getfloat(args, "ki", 0.0f, i, error) || !getfloat(args, "kd", 0.0f, d, error)) { return false; }

        mo::PID pid {};
        bool ok {true};
        if(args.has("ks") && ("auto" != args.get("ks")))
        {
            long ks {0};
            if(!getint(args, "ks", 0, mo::PID::maxshift, 0, ks, error)) { return false; }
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
        if(!getfloat(args, "nominal", 0.0f, n, error) || !getfloat(args, "peak", 0.0f, p, error) || !getfloat(args, "overload", 0.0f, o, error)) { return false; }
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
            for(const auto &item : split(s, ','))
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
        if(!getint(args, "resolution", -32768, 32767, 0, res, error) || !getint(args, "indexoffset", -32768, 32767, 0, off, error) ||
           !getint(args, "poles", 0, 255, 0, poles, error) || !getint(args, "tolerance", 0, 255, 0, tol, error)) { return false; }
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
        return std::string("mode = ") + nameof(controlmodes(), cm) + " (" + hex(mo::Converter::convert(cm), 2) + ")";
    }

    bool formControlMode(const Args &args, can::Address from, can::Address to, can::Frame &frame, std::vector<std::string> &, std::string &error)
    {
        mo::ControlMode cm {mo::ControlMode::Idle};
        if(!getname(args, "mode", controlmodes(), cm, error)) { return false; }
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
        if(!getint(args, "limit", -32768, 32767, 0, v, error)) { return false; }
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
    // SET_MOTOR_PARAM and SET (and the replies of GET_MOTOR_PARAM and GET): the values come from the tables of fields of embot

    std::string effMotorParam(const mpar::Descriptor &d)
    {
        const mpar::ID id = d.getID();
        return "id = " + nameof(motorparamids(), id) + ", " + efffields(mpar::fields(id), d.getdata());
    }

    std::string effGeneric(const gen::Descriptor &d)
    {
        const gen::ID id = d.getID();
        return "id = " + nameof(genericids(), id) + ", " + efffields(gen::fields(id), d.getdata());
    }

    bool formMotorParam(const Args &args, can::Address from, can::Address to, can::Frame &frame, std::vector<std::string> &warnings, std::string &error)
    {
        mpar::ID id {mpar::ID::NONE};
        if(!getname(args, "id", motorparamids(), id, error)) { return false; }
        uint8_t data[6] = {0};
        if(!formfields(args, mpar::fields(id), data, warnings, error)) { return false; }
        mpar::Descriptor desc {};
        desc.load(id, data);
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

    bool formGeneric(const Args &args, can::Address from, can::Address to, can::Frame &frame, std::vector<std::string> &warnings, std::string &error)
    {
        gen::ID id {gen::ID::NONE};
        if(!getname(args, "id", genericids(), id, error)) { return false; }
        uint8_t data[6] = {0};
        if(!formfields(args, gen::fields(id), data, warnings, error)) { return false; }
        gen::Descriptor desc {};
        desc.load(id, data);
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

    // the params which carry no value (see the document: "VALUE is the value associated to param if different from LOCK, UNLOCK, NONE")
    bool novalue(mo::pid::Param p) { return (mo::pid::Param::LOCK == p) || (mo::pid::Param::UNLOCK == p); }

    std::string effPidDescriptor(const mo::pid::Descriptor &d)
    {
        return std::string("type = ") + nameof(pidtypes(), d.getType()) + ", param = " + nameof(pidparams(), d.getParam()) +
               (novalue(d.getParam()) ? std::string {} : ", value = " + fmt(d.getValue()));
    }

    bool formSetPID(const Args &args, can::Address from, can::Address to, can::Frame &frame, std::vector<std::string> &, std::string &error)
    {
        mo::pid::Type t {mo::pid::Type::NONE};
        mo::pid::Param p {mo::pid::Param::NONE};
        float v {0};
        if(!getname(args, "type", pidtypes(), t, error) || !getname(args, "param", pidparams(), p, error) || !getfloat(args, "value", 0.0f, v, error)) { return false; }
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

    std::string reqPID(const mp::Message_GET_PID::Info &i) { return "type = " + nameof(pidtypes(), i.type) + ", param = " + nameof(pidparams(), i.param) + ", motor " + motorof(i.motorindex); }
    std::string reqMotorParam(const mp::Message_GET_MOTOR_PARAM::Info &i) { return "id = " + nameof(motorparamids(), i.id) + ", motor " + motorof(i.motorindex); }
    std::string reqGeneric(const mp::Message_GET::Info &i) { return "id = " + nameof(genericids(), i.id) + ", motor " + motorof(i.motorindex); }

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
        if(!getname(args, "type", pidtypes(), t, error) || !getname(args, "param", pidparams(), p, error)) { return false; }
        const mp::Message_GET_PID::Info info {t, p, motindex(args)};
        return mp::Message_GET_PID::Sender::form(frame, info, to, from);
    }

    bool formGetMotorParam(const Args &args, can::Address from, can::Address to, can::Frame &frame, std::vector<std::string> &, std::string &error)
    {
        mpar::ID id {mpar::ID::NONE};
        if(!getname(args, "id", motorparamids(), id, error)) { return false; }
        const mp::Message_GET_MOTOR_PARAM::Info info {id, motindex(args)};
        return mp::Message_GET_MOTOR_PARAM::Sender::form(frame, info, to, from);
    }

    bool formGetGeneric(const Args &args, can::Address from, can::Address to, can::Frame &frame, std::vector<std::string> &, std::string &error)
    {
        gen::ID id {gen::ID::NONE};
        if(!getname(args, "id", genericids(), id, error)) { return false; }
        const mp::Message_GET::Info info {id, motindex(args)};
        return mp::Message_GET::Sender::form(frame, info, to, from);
    }

    // GET_FIRMWARE_VERSION: request [required protocol major, minor], reply [board, firmware major, minor, build, protocol major, minor, compatible]

    bool formGetFirmware(const Args &args, can::Address from, can::Address to, can::Frame &frame, std::vector<std::string> &, std::string &error)
    {
        long ma {0}, mi {0};
        if(!getint(args, "major", 0, 255, 0, ma, error) || !getint(args, "minor", 0, 255, 0, mi, error)) { return false; }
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
            r.tostring = info.to_string();
            return true;
        }
        mp::Message_GET_FIRMWARE_VERSION::ReplyInfo rep {};
        bool compatible {false};
        if(!mp::Message_GET_FIRMWARE_VERSION::Sender::parse(rep, compatible, frame)) { return false; }
        r.kind = "reply";
        r.effective = "board = " + can::tostring(rep.board) + " (" + std::to_string(embot::core::tointegral(rep.board)) + ")" +
                      ", firmware = " + std::to_string(rep.firmware.major) + "." + std::to_string(rep.firmware.minor) + "." + std::to_string(rep.firmware.build) +
                      ", CAN protocol = " + std::to_string(rep.protocol.major) + "." + std::to_string(rep.protocol.minor) +
                      ", compatible = " + (compatible ? "yes" : "no");
        r.tostring = rep.to_string();
        r.who = "ReplyInfo::to_string() on the sender of the request";
        return true;
    }

    // ---------------------------------------------------------------------------------------------------------------
    // periodic TARGETS: four targets of the same type, target i is for the board w/ address i+1

    bool formTargets(const Args &args, can::Address from, can::Address, can::Frame &frame, std::vector<std::string> &warnings, std::string &error)
    {
        TargetType t {TargetType::RAW};
        if(!getname(args, "type", targettypes(), t, error)) { return false; }
        pe::Message_TARGETS::Info info {from};
        const std::array<const char *, 4> names {"t1", "t2", "t3", "t4"};
        for(uint8_t i = 0; i < names.size(); i++)
        {
            float v {0};
            if(!getfloat(args, names[i], 0.0f, v, error)) { return false; }
            info.set(i, v, t);
            const float step = pe::Message_TARGETS::Info::transform(1, t) - pe::Message_TARGETS::Info::transform(0, t);
            checkstep(warnings, names[i], v, info.get(i, t), step, targetunit(t));
        }
        return pe::Message_TARGETS::Sender::form(frame, info, from);
    }

    bool describeTargets(const can::Frame &frame, const Args &args, Result &r)
    {
        pe::Message_TARGETS::Info info {};
        if(!pe::Message_TARGETS::Receiver::parse(info, frame)) { return false; }
        TargetType t {TargetType::RAW};
        std::string err {};
        if(args.has("type")) { getname(args, "type", targettypes(), t, err); }
        r.effective = "from " + std::to_string(info.canaddress) + ": ";
        for(uint8_t i = 0; i < pe::Message_TARGETS::Info::numberoftargets; i++)
        {
            r.effective += std::string((0 == i) ? "" : ", ") + "board " + std::to_string(i+1) + " = " + fmt(info.get(i, t)) + " " + targetunit(t);
        }
        if(TargetType::RAW == t)
        {
            r.effective += "   (use --type " + listof(targettypes()) + " to convert)";
        }
        r.tostring = info.to_string();
        return true;
    }

    // ---------------------------------------------------------------------------------------------------------------
    // periodic messages sent by the boards: FOC, STATUS, ADDITIONAL_STATUS.
    // forming them is useful to simulate a board towards its receiver (the ems, a simulink model, ...)

    bool formFOC(const Args &args, can::Address from, can::Address, can::Frame &frame, std::vector<std::string> &warnings, std::string &error)
    {
        float c {0}, v {0}, p {0};
        if(!getfloat(args, "current", 0.0f, c, error) || !getfloat(args, "velocity", 0.0f, v, error) || !getfloat(args, "position", 0.0f, p, error)) { return false; }
        pe::Message_FOC::Info info {};
        info.canaddress = from;
        info.setCurrent(c);
        info.setVelocity(v);
        info.setPosition(p);
        checkstep(warnings, "current", c, info.getCurrent(), mo::Converter::milli2amp, "A");
        checkstep(warnings, "velocity", v, info.getVelocity(), mo::Converter::vel2dps, "deg/s");
        checkstep(warnings, "position", p, info.getPosition(), mo::Converter::icubdeg2deg, "deg");
        return pe::Message_FOC::Sender::form(frame, info, from);
    }

    bool describeFOC(const can::Frame &frame, const Args &, Result &r)
    {
        pe::Message_FOC::Info info {};
        if(!pe::Message_FOC::Receiver::parse(info, frame)) { return false; }
        r.effective = "from " + std::to_string(info.canaddress) + ": current = " + fmt(info.getCurrent()) + " A, velocity = " + fmt(info.getVelocity()) +
                      " deg/s, position = " + fmt(info.getPosition()) + " deg";
        r.tostring = info.to_string();
        return true;
    }

    bool formStatus(const Args &args, can::Address from, can::Address, can::Frame &frame, std::vector<std::string> &warnings, std::string &error)
    {
        // the control mode: a name or a number (a number allows to send also a value which is not a valid control mode)
        uint8_t cm {0};
        mo::ControlMode m {mo::ControlMode::Idle};
        long n {0};
        if(lookup(controlmodes(), args.get("mode"), m)) { cm = mo::Converter::convert(m); }
        else if(toint(args.get("mode"), 0, 255, n)) { cm = static_cast<uint8_t>(n); }
        else { error = "--mode needs one of " + listof(controlmodes()) + " or a number in [0, 255], not '" + args.get("mode") + "'"; return false; }

        long qe {0};
        uint32_t fa {0};
        float pwm {0};
        if(!getint(args, "qestate", 0, 255, 0, qe, error) || !getfloat(args, "pwm", 0.0f, pwm, error)) { return false; }
        if(args.has("faults") && !touint32(args.get("faults"), fa))
        {
            error = "--faults needs an integer in [0, 0xFFFFFFFF], not '" + args.get("faults") + "'";
            return false;
        }
        const mo::PWM cpwm = mo::Converter::to_can_percentage(pwm);
        checkstep(warnings, "pwm", pwm, mo::Converter::to_percentage(cpwm), 1.0f / 320.0f, "%");
        const pe::Message_STATUS::Info info {from, cm, static_cast<uint8_t>(qe), cpwm, fa};
        return pe::Message_STATUS::Sender::form(frame, info, from);
    }

    bool describeStatus(const can::Frame &frame, const Args &, Result &r)
    {
        pe::Message_STATUS::Info info {};
        if(!pe::Message_STATUS::Receiver::parse(info, frame)) { return false; }
        r.effective = "from " + std::to_string(info.canaddress) + ": mode = " + nameof(controlmodes(), info.getControlMode()) + " (" + hex(info.controlmode, 2) + ")" +
                      ", quadencoderstate = " + hex(info.quadencoderstate, 2) + ", pwm = " + fmt(info.getPWM()) + " %" +
                      ", motorfaultstate = " + hex(info.motorfaultstate, 8);
        r.tostring = info.to_string();
        return true;
    }

    bool formAdditionalStatus(const Args &args, can::Address from, can::Address, can::Frame &frame, std::vector<std::string> &, std::string &error)
    {
        long t {0};
        if(!getint(args, "temperature", -32768, 32767, 0, t, error)) { return false; }
        std::vector<uint8_t> b {};
        if(args.has("tbd") && !tobytes(args.get("tbd"), 2, b, error)) { error = "--tbd: " + error; return false; }
        b.resize(2, 0);
        const pe::Message_ADDITIONAL_STATUS::Info info {from, b[0], b[1], static_cast<int16_t>(t)};
        return pe::Message_ADDITIONAL_STATUS::Sender::form(frame, info, from);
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

        static const std::vector<Entry> r = [&]()
        {
            const std::string modes = listof(controlmodes());
            const std::string ptypes = listof(pidtypes());
            const std::string pparams = listof(pidparams());
            const std::string mpids = listof(motorparamids());
            const std::string gids = listof(genericids());

            // SET_PID: LOCK and UNLOCK carry no value, the other params carry a float
            std::vector<std::string> withvalue {}, without {};
            for(const auto &p : pidparams()) { (novalue(p.second) ? without : withvalue).push_back(p.first); }
            const std::vector<Variant> pidvariants {
                {without, {}},
                {withvalue, { {"value", "float", "?", true, "", "0.75"} }}
            };

            // TARGETS: the unit of the targets depends on --type
            std::vector<Variant> targetvariants {};
            const std::map<TargetType, std::string> texample {
                {TargetType::RAW, "100"}, {TargetType::CURRENT, "1.5"}, {TargetType::VOLTAGE, "12.5"}, {TargetType::VELOCITY, "90"}, {TargetType::POSITION, "45"}
            };
            for(const auto &t : targettypes())
            {
                const std::string u = targetunit(t.second);
                targetvariants.emplace_back(std::vector<std::string> {t.first}, std::vector<Param> {
                    {"t1", "float", u, false, "0", texample.at(t.second)}, {"t2", "float", u, false, "0", ""},
                    {"t3", "float", u, false, "0", ""}, {"t4", "float", u, false, "0", ""}
                });
            }

            return std::vector<Entry> {
                // polling: SET
                {POL, "SET_CONTROL_MODE", v(CMD::SET_CONTROL_MODE),
                    Spec {{ {"mode", modes, "", true, "", "Current"} }},
                    formControlMode, describeControlMode, ""},
                {POL, "SET_CURRENT_LIMIT", v(CMD::SET_CURRENT_LIMIT),
                    Spec {{ {"nominal", "float", "A", true, "", "2.5"}, {"peak", "float", "A", true, "", "5"}, {"overload", "float", "A", true, "", "3"} }},
                    formCurrentLimit, describeCurrentLimit, ""},
                {POL, "SET_POS_PID", v(CMD::SET_POS_PID), pidgains(mo::PIDtype::POS, "2.5", "0.1", "0"),
                    formPID<mp::Message_SET_POS_PID, mo::PIDtype::POS>, describePID<mp::Message_SET_POS_PID>, ""},
                {POL, "SET_CURRENT_PID", v(CMD::SET_CURRENT_PID), pidgains(mo::PIDtype::CURR, "1.2", "0.2", "0"),
                    formPID<mp::Message_SET_CURRENT_PID, mo::PIDtype::CURR>, describePID<mp::Message_SET_CURRENT_PID>, ""},
                {POL, "SET_VELOCITY_PID", v(CMD::SET_VELOCITY_PID), pidgains(mo::PIDtype::VEL, "0.05", "1.2", "0"),
                    formPID<mp::Message_SET_VELOCITY_PID, mo::PIDtype::VEL>, describePID<mp::Message_SET_VELOCITY_PID>, ""},
                {POL, "SET_MOTOR_CONFIG", v(CMD::SET_MOTOR_CONFIG),
                    Spec {{ {"flags", "none|list|int", "list of encoder,hall,tsens,index,speedenc,verbose", true, "", "encoder,index"},
                            {"resolution", "int", "", true, "", "4096"}, {"indexoffset", "int", "", true, "", "0"},
                            {"poles", "int", "number of poles", true, "", "8"}, {"tolerance", "int", "", true, "", "0"} }},
                    formMotorConfig, describeMotorConfig, ""},
                {POL, "SET_TEMPERATURE_LIMIT", v(CMD::SET_TEMPERATURE_LIMIT),
                    Spec {{ {"limit", "int", "raw, it depends on the sensor (PT100, PT1000)", true, "", "3000"} }},
                    formTemperatureLimit, describeTemperatureLimit, ""},
                {POL, "SET_MOTOR_PARAM", v(CMD::SET_MOTOR_PARAM),
                    Spec {{}, "id", fieldvariants(motorparamids(), mpar::fields), "HALL"},
                    formMotorParam, describeMotorParam, "the values of each --id come from embot::prot::can::motor::motorparam::fields()"},
                {POL, "SET", v(CMD::SET),
                    Spec {{}, "id", fieldvariants(genericids(), gen::fields), "TargetPOS"},
                    formGeneric, describeGeneric, "the values of each --id come from embot::prot::can::motor::generic::fields()"},
                {POL, "SET_PID", v(CMD::SET_PID),
                    Spec {{ {"type", ptypes, "", true, "", "VEL"} }, "param", pidvariants, "KFF"},
                    formSetPID, describeSetPID, "--value is a float32, so it does not lose resolution. its unit is not documented"},
                // polling: GET (request and reply)
                {POL, "GET_CONTROL_MODE", v(CMD::GET_CONTROL_MODE), Spec {},
                    formGETmotor<mp::Message_GET_CONTROL_MODE>,
                    describeGET<mp::Message_GET_CONTROL_MODE, 1, reqMotor<mp::Message_GET_CONTROL_MODE::Info>, repControlMode>, ""},
                {POL, "GET_CURRENT_LIMIT", v(CMD::GET_CURRENT_LIMIT), Spec {},
                    formGETmotor<mp::Message_GET_CURRENT_LIMIT>,
                    describeGET<mp::Message_GET_CURRENT_LIMIT, 1, reqMotor<mp::Message_GET_CURRENT_LIMIT::Info>, repCurrentLimit>, ""},
                {POL, "GET_MOTOR_CONFIG", v(CMD::GET_MOTOR_CONFIG), Spec {},
                    formGETmotor<mp::Message_GET_MOTOR_CONFIG>,
                    describeGET<mp::Message_GET_MOTOR_CONFIG, 1, reqMotor<mp::Message_GET_MOTOR_CONFIG::Info>, repMotorConfig>, ""},
                {POL, "GET_TEMPERATURE_LIMIT", v(CMD::GET_TEMPERATURE_LIMIT), Spec {},
                    formGETmotor<mp::Message_GET_TEMPERATURE_LIMIT>,
                    describeGET<mp::Message_GET_TEMPERATURE_LIMIT, 1, reqMotor<mp::Message_GET_TEMPERATURE_LIMIT::Info>, repTemperatureLimit>, ""},
                {POL, "GET_POS_PID", v(CMD::GET_POS_PID), Spec {},
                    formGETmotor<mp::Message_GET_POS_PID>,
                    describeGET<mp::Message_GET_POS_PID, 1, reqMotor<mp::Message_GET_POS_PID::Info>, repPID<mp::Message_GET_POS_PID::ReplyInfo>>, ""},
                {POL, "GET_CURRENT_PID", v(CMD::GET_CURRENT_PID), Spec {},
                    formGETmotor<mp::Message_GET_CURRENT_PID>,
                    describeGET<mp::Message_GET_CURRENT_PID, 1, reqMotor<mp::Message_GET_CURRENT_PID::Info>, repPID<mp::Message_GET_CURRENT_PID::ReplyInfo>>, ""},
                {POL, "GET_VELOCITY_PID", v(CMD::GET_VELOCITY_PID), Spec {},
                    formGETmotor<mp::Message_GET_VELOCITY_PID>,
                    describeGET<mp::Message_GET_VELOCITY_PID, 1, reqMotor<mp::Message_GET_VELOCITY_PID::Info>, repPID<mp::Message_GET_VELOCITY_PID::ReplyInfo>>, ""},
                {POL, "GET_PID", v(CMD::GET_PID),
                    Spec {{ {"type", ptypes, "", true, "", "CURR"}, {"param", pparams, "", true, "", "KP"} }},
                    formGetPID, describeGET<mp::Message_GET_PID, 3, reqPID, repPidDescriptor>, ""},
                {POL, "GET_MOTOR_PARAM", v(CMD::GET_MOTOR_PARAM),
                    Spec {{ {"id", mpids, "", true, "", "HALL"} }},
                    formGetMotorParam, describeGET<mp::Message_GET_MOTOR_PARAM, 2, reqMotorParam, repMotorParam>, ""},
                {POL, "GET", v(CMD::GET),
                    Spec {{ {"id", gids, "", true, "", "TargetPOS"} }},
                    formGetGeneric, describeGET<mp::Message_GET, 2, reqGeneric, repGeneric>, ""},
                {POL, "GET_FIRMWARE_VERSION", v(CMD::GET_FIRMWARE_VERSION),
                    Spec {{ {"major", "int", "required CAN protocol", false, "0", "1"}, {"minor", "int", "required CAN protocol", false, "0", "3"} }},
                    formGetFirmware, describeGetFirmware, ""},
                // periodic
                {PER, "TARGETS", w(PCMD::TARGETS),
                    Spec {{}, "type", targetvariants, "current"},
                    formTargets, describeTargets,
                    "alias EMSTO2FOC_DESIRED_CURRENT. broadcast: --tN is for the board w/ address N. --type must match the control mode of the boards: "
                    "current (Current), voltage (OpenLoop), velocity (SpeedVoltage), position (Position). in --decode, --type converts the values"},
                {PER, "FOC", w(PCMD::FOC),
                    Spec {{ {"current", "float", "A", false, "0", "1.5"}, {"velocity", "float", "deg/s", false, "0", "-90"}, {"position", "float", "deg", false, "0", "123.4"} }},
                    formFOC, describeFOC,
                    "sent by the board w/ address --from. velocity has a resolution of 5.49 deg/s, position is on 32 bits (no wrap around at +/-180 deg). decode w/ --id 0x1<address>0"},
                {PER, "STATUS", w(PCMD::STATUS),
                    Spec {{ {"mode", modes + "|number", "", true, "", "Current"}, {"qestate", "int", "flags of the quadrature encoder", false, "0", "0x02"},
                            {"pwm", "float", "%", false, "0", "30"}, {"faults", "int", "flags of the motor faults, 32 bits", false, "0", "0x40"} }},
                    formStatus, describeStatus,
                    "sent by the board w/ address --from. --mode takes also a number, to send a value which is not a valid control mode. decode w/ --id 0x1<address>3"},
                {PER, "ADDITIONAL_STATUS", w(PCMD::ADDITIONAL_STATUS),
                    Spec {{ {"temperature", "int", "raw", true, "", "812"}, {"tbd", "\"2 bytes in hex\"", "", false, "00 00", ""} }},
                    formAdditionalStatus, describeAdditionalStatus,
                    "sent by the board w/ address --from. decode w/ --id 0x1<address>C"}
            };
        }();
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
    // forming and printing

    struct Formed
    {
        bool ok {false};
        can::Frame frame {};
        std::vector<std::string> warnings {};
        std::string error {};
    };

    Formed form(const Entry &e, const Args &args)
    {
        Formed f {};
        long from {0}, to {1}, motor {0};
        if(!getint(args, "from", 0, 15, 0, from, f.error) || !getint(args, "to", 0, 15, 1, to, f.error) || !getint(args, "motor", 0, 1, 0, motor, f.error)) { return f; }
        f.ok = e.former(args, static_cast<can::Address>(from), static_cast<can::Address>(to), f.frame, f.warnings, f.error);
        if(!f.ok && f.error.empty()) { f.error = "embot cannot form the frame"; }
        return f;
    }

    std::string quoted(const std::string &s) { return (std::string::npos != s.find(' ')) ? "\"" + s + "\"" : s; }

    // an example built w/ the example values of the Spec, formed for real
    void printexample(const Entry &e, const std::string &key)
    {
        std::map<std::string, std::string> m {};
        std::string line = std::string("canpayloadof") + (e.polling() ? "" : " --cls " + clsname(e.clas)) + " --cmd " + e.cmd;
        auto add = [&](const Param &p)
        {
            if(p.example.empty()) { return; }
            m[p.name] = p.example;
            line += " --" + p.name + " " + quoted(p.example);
        };
        for(const auto &p : e.spec.params) { add(p); }
        if(!e.spec.selector.empty())
        {
            std::string canonicalkey {};
            const Variant *v = findvariant(e.spec, key.empty() ? e.spec.examplekey : key, canonicalkey);
            if(nullptr == v) { return; }
            m[e.spec.selector] = canonicalkey;
            line += " --" + e.spec.selector + " " + canonicalkey;
            for(const auto &p : v->params) { add(p); }
        }
        const Formed f = form(e, Args {m});
        if(f.ok)
        {
            std::printf("example: %s\n   gives: [%s] w/ id = 0x%03X\n", line.c_str(), tohex(f.frame.data, f.frame.size).c_str(), static_cast<unsigned>(f.frame.id));
        }
    }

    // the help of a message. if key is not empty, only for the variant of that key
    void printhelp(const Entry &e, const std::string &key)
    {
        const Spec &sp = e.spec;
        std::vector<std::string> head {};
        for(const auto &p : sp.params) { head.push_back(p.usage()); }

        // "needs" if some value is mandatory, "accepts" if all of them have a default
        auto anymandatory = [](const std::vector<Param> &ps) { return std::any_of(ps.begin(), ps.end(), [](const Param &p) { return p.mandatory; }); };
        if(sp.selector.empty())
        {
            const char *verb = anymandatory(sp.params) ? "needs" : "accepts";
            std::printf("--cmd %s %s: %s\n", e.cmd.c_str(), verb, head.empty() ? "nothing more" : join(head, " ").c_str());
        }
        else
        {
            std::string canonicalkey {};
            const Variant *only = key.empty() ? nullptr : findvariant(sp, key, canonicalkey);
            head.push_back("--" + sp.selector + (only ? " " + canonicalkey : std::string {}));
            if(nullptr != only)
            {   // the variant on one line
                for(const auto &p : only->params) { head.push_back(p.usage()); }
                std::printf("--cmd %s needs: %s\n", e.cmd.c_str(), join(head, " ").c_str());
            }
            else
            {
                std::printf("--cmd %s needs: %s, and then:\n", e.cmd.c_str(), join(head, " ").c_str());
            }
            // one line per variant, w/ the keys in a column
            size_t width {0};
            std::vector<std::pair<std::string, std::string>> lines {};
            for(const auto &v : sp.variants)
            {
                if(nullptr != only) { break; }
                std::vector<std::string> ps {};
                for(const auto &p : v.params) { ps.push_back(p.usage()); }
                const std::string left = "--" + sp.selector + " " + join(v.keys, "|");
                lines.emplace_back(left, ps.empty() ? "(nothing more)" : join(ps, " "));
                width = std::max(width, left.size());
            }
            for(const auto &l : lines)
            {
                std::printf("  %-*s  %s\n", static_cast<int>(width), l.first.c_str(), l.second.c_str());
            }
        }
        std::vector<std::string> fo {};
        for(const auto &p : frameoptions(e.clas)) { fo.push_back(p.usage()); }
        std::printf("frame options: %s\n", join(fo, " ").c_str());
        if(!e.note.empty()) { std::printf("note: %s\n", e.note.c_str()); }
        printexample(e, key);
    }

    void printlist()
    {
        std::printf("canpayloadof forms the CAN frame of an iCub motor CAN message from its values, and decodes it\n\n");
        std::printf("usage:\n");
        std::printf("  canpayloadof --cls <class> --cmd <message>                     it tells which values the message needs\n");
        std::printf("  canpayloadof --cls <class> --cmd <message> --<value> ...       it prints the frame and the effective values\n");
        std::printf("  canpayloadof --decode \"65 00 70 00 10 00 20 0C\" [--id 0x001]   it decodes a frame (w/out --id: class pollingMotorControl)\n");
        std::printf("  (--msg is an alias of --cmd, --cls is pollingMotorControl if omitted)\n\n");
        std::printf("managed messages:\n");
        for(const auto &e : registry())
        {
            std::printf("  --cls %-20s --cmd %s\n", clsname(e.clas).c_str(), e.cmd.c_str());
        }
    }

    void printframe(const Entry &e, const can::Frame &frame, bool idknown, const Args &args)
    {
        Result r {};
        const bool ok = e.describer(frame, args, r);
        const std::string kind = r.kind.empty() ? "" : " (" + r.kind + ")";
        std::printf("%s%s: payload = [%s]\n", e.cmd.c_str(), kind.c_str(), tohex(frame.data, frame.size).c_str());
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
            if(!getint(args, "id", 0, 0x7FF, 0, id, error)) { std::fprintf(stderr, "error: %s\n", error.c_str()); return 1; }
            frame.id = static_cast<uint32_t>(id);
            clas = can::frame2clas(frame);
            idknown = true;
        }
        else if(args.has("cls") && !lookup(classes(), args.get("cls"), clas))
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
    if(args.has("cls") && !lookup(classes(), args.get("cls"), clas))
    {
        std::fprintf(stderr, "error: unknown --cls %s. use %s\n", args.get("cls").c_str(), listof(classes()).c_str());
        return 1;
    }

    if(!args.has("cmd") || args.has("list"))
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

    const Spec &sp = e->spec;

    // the variant chosen by the selector
    const Variant *v {nullptr};
    std::string key {};
    if(!sp.selector.empty() && args.has(sp.selector))
    {
        v = findvariant(sp, args.get(sp.selector), key);
        if(nullptr == v)
        {
            std::fprintf(stderr, "error: --%s needs one of %s, not '%s'\n\n", sp.selector.c_str(), join(allkeys(sp), "|").c_str(), args.get(sp.selector).c_str());
            printhelp(*e, "");
            return 1;
        }
    }

    if(args.has("help"))
    {
        printhelp(*e, key);
        return 0;
    }

    // the known options: of the frame, of the message and of the chosen variant
    std::set<std::string> known {"cls", "cmd"};
    for(const auto &p : frameoptions(e->clas)) { known.insert(p.name); }
    for(const auto &p : sp.params) { known.insert(p.name); }
    if(!sp.selector.empty()) { known.insert(sp.selector); }
    if(nullptr != v) { for(const auto &p : v->params) { known.insert(p.name); } }
    else { for(const auto &vv : sp.variants) { for(const auto &p : vv.params) { known.insert(p.name); } } }
    for(const auto &n : args.names())
    {
        if(0 != known.count(n)) { continue; }
        // maybe it is a value of another variant
        std::vector<std::string> of {};
        for(const auto &vv : sp.variants)
        {
            for(const auto &p : vv.params) { if(p.name == n) { of.push_back(join(vv.keys, "|")); } }
        }
        if(!of.empty())
        {
            std::fprintf(stderr, "error: --%s is not a value of %s --%s %s: it is of --%s %s\n\n", n.c_str(), e->cmd.c_str(), sp.selector.c_str(), key.c_str(),
                         sp.selector.c_str(), join(of, ", ").c_str());
            printhelp(*e, key);
        }
        else
        {
            std::fprintf(stderr, "error: --%s is not a value of %s\n\n", n.c_str(), e->cmd.c_str());
            printhelp(*e, key);
        }
        return 1;
    }

    // which values are given and which are missing
    bool anyvalue {false};
    std::vector<std::string> missing {};
    auto scan = [&](const std::vector<Param> &ps)
    {
        for(const auto &p : ps)
        {
            if(args.has(p.name)) { anyvalue = true; }
            else if(p.mandatory) { missing.push_back("--" + p.name); }
        }
    };
    scan(sp.params);
    if(nullptr != v) { scan(v->params); }
    const bool selectorgiven = (nullptr != v);
    const bool anyframe = args.has("from") || args.has("to") || args.has("motor");

    // w/ only --cmd: the help of the message
    if(sp.hasvalues() && !anyvalue && !selectorgiven && !anyframe)
    {
        printhelp(*e, "");
        return 0;
    }
    if(!sp.selector.empty() && !selectorgiven)
    {
        missing.insert(missing.begin(), "--" + sp.selector);
    }
    if(!missing.empty())
    {
        // w/ only the selector: the help of its variant
        if(selectorgiven && !anyvalue && !anyframe)
        {
            printhelp(*e, key);
            return 0;
        }
        std::fprintf(stderr, "error: %s%s needs also %s\n\n", e->cmd.c_str(), selectorgiven ? (" --" + sp.selector + " " + key).c_str() : "", join(missing, " ").c_str());
        printhelp(*e, key);
        return 1;
    }

    const Formed f = form(*e, args);
    if(!f.ok)
    {
        std::fprintf(stderr, "error: %s\n", f.error.c_str());
        return 1;
    }
    printframe(*e, f.frame, true, args);
    for(const auto &w : f.warnings) { std::printf("  warning: %s\n", w.c_str()); }
    return 0;
}
