

/*
 * Copyright (C) 2026 MESH - Istituto Italiano di Tecnologia
 * Author:  Marco Accame
 * email:   marco.accame@iit.it
*/

// the dictionary of amcmj1: the variables and the operations that the host (tether.py) sees.
//
// to add a variable or an operation, read the explanations before the tables variables[] and operations[]
// the types, the typed handles and amcmj1::dict::dictionary are declared in dictionary.amcmj1.h

// api
#include "dictionary.amcmj1.h"

// other dependencies
#include "amcmj1_gateway.h"
#include "amcmj1_dummy.h"
#include "embot_svc_theTETHERservice.h"
#include "embot_svc_theLEDmanager.h"
#include "embot_hw_led.h"
#include <cstdint>
#include <cmath>

namespace tether = embot::svc::tether;


// ---- the shared variables of amcmj1. only ID, access and name are written by hand: size, type and fields
//      come from the C++ objects
//
//      in here we make an example of how to add some variables in the Dictionary:
//      - uint64_t timeoflife: because it can be useful
//      - uint32_t dummyUINT32: as an example for a scalar value modified by the control thread
//      - dummy::DummySTRUCT dummySTRUCT: as an example for a struct value w/ an array inside
//      - float dummyARRAY[3]: as an example for an array of scalars
//      - dummy::DummyMODE dummyMODE: as an example for an enum, which is a scalar
//      - dummy::DummyCLOCK dummyCLOCK: as an example for a struct computed when it is read, w/ some padding inside
//      - three structs used by the PAXini sensor: PAXcfg, PAXstatus, PAXvalue
//      - five structs used by the CubeMars motor: CUBEcfg, CUBEstatus, CUBEstate, CUBEmit, CUBEservo
//      - five of the link w/ the Speedgoat: GWlimits, PAXtorque, MOTORstate, GWstats, GWload (all RO: the Speedgoat does not use set<>
//        on them, it sends the command packets)
//      - four of the macromotor (amcmj1_motdriver.h): MOTORpids, MOTORsetup, MOTORtarget, MOTORstatus. all RO: copies of what the
//        Speedgoat gave on its sockets, written by the gateway thread
//      - one of the position sensor (amcmj1_posdriver.h): POSstate, RO
//      - the MIT of the bench (CUBEmit), RO: written by OPcubeMIT
//      - the bench of the macromotor: MOTORrequest, MOTORreply, MOTORtarget, RO (see OPmotorPIDS ... OPmotorTARGET)

namespace amcmj1::vars {

    // the memory. it is accessed only through theTETHERservice::sharedvariables(), w/ the typed handles of dictionary.amcmj1.h:
    // this is why it is not visible outside this file
    namespace {

        uint64_t timeoflife {0};
        uint32_t dummyUINT32 {0};
        dummy::DummySTRUCT dummySTRUCT {};
        float dummyARRAY[3] {0.0f, 0.0f, 0.0f};
        dummy::DummyMODE dummyMODE {dummy::DummyMODE::idle};
        dummy::DummyCLOCK dummyCLOCK {};
        pax::PAXcfg paxcfg {};
        pax::PAXstatus paxstatus {};
        pax::PAXvalue paxvalue {};
        cube::CUBEcfg cubecfg {};
        cube::CUBEstatus cubestatus {};
        cube::CUBEstate cubestate {};
        cube::CUBEmit cubemit {};
        cube::CUBEservo cubeservo {};
        gateway::GWlimits cubelimits {};
        gateway::PAXtorque paxtorque {};
        gateway::MOTORstate motorstate {};
        mot::MOTORpids motorpids {};
        mot::MOTORsetup motorsetup {};
        mot::MOTORtarget motortarget {};
        mot::MOTORstatus motorstatus {};
        pos::POSstate posstate {};
        gateway::GWstats gwstats {};
        gateway::GWload gwload {};
        cube::CUBEmit cubebench {};
        mot::MOTORrequest motorrequest {};
        mot::MOTORreply motorreply {};
        mot::MOTORtarget motorbench {};

    } // namespace

    // called when the variable timeoflife is accessed in reading through theTETHERservice::sharedvariables() via vTimeoflife
    void refreshtimeoflife(tether::ID, void *memory, uint16_t size)
    {
        *static_cast<uint64_t *>(memory) = static_cast<uint64_t>(embot::core::now());
    }

    // same as above but for a struct: it fills all the members that must be fresh
    void refreshdummyCLOCK(tether::ID, void *memory, uint16_t size)
    {
        dummy::DummyCLOCK *c {static_cast<dummy::DummyCLOCK *>(memory)};
        const embot::core::Time now {embot::core::now()};
        c->microseconds = static_cast<uint64_t>(now);
        c->seconds = static_cast<uint32_t>(now / embot::core::time1second);
    }

    constexpr tether::Field dummySTRUCTfields[]
    {
        TETHER_FIELD(dummy::DummySTRUCT, first), TETHER_FIELD(dummy::DummySTRUCT, second)
    };

    constexpr tether::Field dummyCLOCKfields[]
    {
        TETHER_FIELD(dummy::DummyCLOCK, microseconds), TETHER_FIELD(dummy::DummyCLOCK, seconds)
    };

    constexpr tether::Field paxcfgfields[]
    {
        TETHER_FIELD(pax::PAXcfg, canid), TETHER_FIELD(pax::PAXcfg, ratehz)
    };

    constexpr tether::Field paxstatusfields[]
    {
        TETHER_FIELD(pax::PAXstatus, state), TETHER_FIELD(pax::PAXstatus, lastcommand),
        TETHER_FIELD(pax::PAXstatus, errors), TETHER_FIELD(pax::PAXstatus, commands)
    };

    constexpr tether::Field paxvaluefields[]
    {
        TETHER_FIELD(pax::PAXvalue, force), TETHER_FIELD(pax::PAXvalue, torque), TETHER_FIELD(pax::PAXvalue, counter)
    };

    constexpr tether::Field cubecfgfields[]
    {
        TETHER_FIELD(cube::CUBEcfg, canid), TETHER_FIELD(cube::CUBEcfg, repeatms), TETHER_FIELD(cube::CUBEcfg, watchdogms)
    };

    constexpr tether::Field cubestatusfields[]
    {
        TETHER_FIELD(cube::CUBEstatus, state), TETHER_FIELD(cube::CUBEstatus, lastcommand), TETHER_FIELD(cube::CUBEstatus, errors),
        TETHER_FIELD(cube::CUBEstatus, commands), TETHER_FIELD(cube::CUBEstatus, watchdogs)
    };

    constexpr tether::Field cubestatefields[]
    {
        TETHER_FIELD(cube::CUBEstate, pos), TETHER_FIELD(cube::CUBEstate, vel), TETHER_FIELD(cube::CUBEstate, current),
        TETHER_FIELD(cube::CUBEstate, temp), TETHER_FIELD(cube::CUBEstate, error), TETHER_FIELD(cube::CUBEstate, counter)
    };

    constexpr tether::Field cubemitfields[]
    {
        TETHER_FIELD(cube::CUBEmit, kp), TETHER_FIELD(cube::CUBEmit, kd), TETHER_FIELD(cube::CUBEmit, pos),
        TETHER_FIELD(cube::CUBEmit, vel), TETHER_FIELD(cube::CUBEmit, torque), TETHER_FIELD(cube::CUBEmit, seq)
    };

    constexpr tether::Field cubeservofields[]
    {
        TETHER_FIELD(cube::CUBEservo, packet), TETHER_FIELD(cube::CUBEservo, a), TETHER_FIELD(cube::CUBEservo, b),
        TETHER_FIELD(cube::CUBEservo, c), TETHER_FIELD(cube::CUBEservo, seq)
    };

    constexpr tether::Field gwlimitsfields[]
    {
        TETHER_FIELD(gateway::GWlimits, kp), TETHER_FIELD(gateway::GWlimits, kd), TETHER_FIELD(gateway::GWlimits, pos),
        TETHER_FIELD(gateway::GWlimits, vel), TETHER_FIELD(gateway::GWlimits, torque)
    };

    constexpr tether::Field paxtorquefields[]
    {
        TETHER_FIELD(gateway::PAXtorque, torque), TETHER_FIELD(gateway::PAXtorque, counter)
    };

    constexpr tether::Field motorstatefields[]
    {
        TETHER_FIELD(mot::MOTORstate, current), TETHER_FIELD(mot::MOTORstate, velocity), TETHER_FIELD(mot::MOTORstate, position),
        TETHER_FIELD(mot::MOTORstate, pwm), TETHER_FIELD(mot::MOTORstate, faults), TETHER_FIELD(mot::MOTORstate, counter),
        TETHER_FIELD(mot::MOTORstate, controlmode), TETHER_FIELD(mot::MOTORstate, configured), TETHER_FIELD(mot::MOTORstate, emulated),
        TETHER_FIELD(mot::MOTORstate, gwfault)
    };

    constexpr tether::Field motorpidsfields[]
    {
        TETHER_FIELD(mot::MOTORpids, curkp), TETHER_FIELD(mot::MOTORpids, curki), TETHER_FIELD(mot::MOTORpids, curkd),
        TETHER_FIELD(mot::MOTORpids, velkp), TETHER_FIELD(mot::MOTORpids, velki), TETHER_FIELD(mot::MOTORpids, velkd)
    };

    constexpr tether::Field motorsetupfields[]
    {
        TETHER_FIELD(mot::MOTORsetup, nominal), TETHER_FIELD(mot::MOTORsetup, peak), TETHER_FIELD(mot::MOTORsetup, overload),
        TETHER_FIELD(mot::MOTORsetup, flags), TETHER_FIELD(mot::MOTORsetup, poles), TETHER_FIELD(mot::MOTORsetup, entlr),
        TETHER_FIELD(mot::MOTORsetup, reserved), TETHER_FIELD(mot::MOTORsetup, rotencres), TETHER_FIELD(mot::MOTORsetup, rotindexoff)
    };

    constexpr tether::Field motortargetfields[]
    {
        TETHER_FIELD(mot::MOTORtarget, value), TETHER_FIELD(mot::MOTORtarget, mode), TETHER_FIELD(mot::MOTORtarget, reserved),
        TETHER_FIELD(mot::MOTORtarget, seq)
    };

    constexpr tether::Field motorstatusfields[]
    {
        TETHER_FIELD(mot::MOTORstatus, targets), TETHER_FIELD(mot::MOTORstatus, rejected), TETHER_FIELD(mot::MOTORstatus, watchdogs),
        TETHER_FIELD(mot::MOTORstatus, modes), TETHER_FIELD(mot::MOTORstatus, refused)
    };

    constexpr tether::Field motorrequestfields[]
    {
        TETHER_FIELD(mot::MOTORrequest, seq), TETHER_FIELD(mot::MOTORrequest, op), TETHER_FIELD(mot::MOTORrequest, mode),
        TETHER_FIELD(mot::MOTORrequest, reserved),
        TETHER_FIELD(mot::MOTORrequest, curkp), TETHER_FIELD(mot::MOTORrequest, curki), TETHER_FIELD(mot::MOTORrequest, curkd),
        TETHER_FIELD(mot::MOTORrequest, velkp), TETHER_FIELD(mot::MOTORrequest, velki), TETHER_FIELD(mot::MOTORrequest, velkd),
        TETHER_FIELD(mot::MOTORrequest, nominal), TETHER_FIELD(mot::MOTORrequest, peak), TETHER_FIELD(mot::MOTORrequest, overload),
        TETHER_FIELD(mot::MOTORrequest, flags), TETHER_FIELD(mot::MOTORrequest, poles), TETHER_FIELD(mot::MOTORrequest, entlr),
        TETHER_FIELD(mot::MOTORrequest, reserved2), TETHER_FIELD(mot::MOTORrequest, rotencres), TETHER_FIELD(mot::MOTORrequest, rotindexoff)
    };

    constexpr tether::Field motorreplyfields[]
    {
        TETHER_FIELD(mot::MOTORreply, seq), TETHER_FIELD(mot::MOTORreply, op), TETHER_FIELD(mot::MOTORreply, done),
        TETHER_FIELD(mot::MOTORreply, outcome), TETHER_FIELD(mot::MOTORreply, reserved)
    };

    // the argument of OPmotorTARGET: the same of MOTORtarget, w/out seq (the operation increments it). reserved is not
    // described: the host sees it as padding and does not have to give it
    constexpr tether::Field targetcmdfields[]
    {
        TETHER_FIELD(mot::TargetCmd, value), TETHER_FIELD(mot::TargetCmd, mode)
    };

    constexpr tether::Field posstatefields[]
    {
        TETHER_FIELD(pos::POSstate, position), TETHER_FIELD(pos::POSstate, counter), TETHER_FIELD(pos::POSstate, errors),
        TETHER_FIELD(pos::POSstate, raw), TETHER_FIELD(pos::POSstate, flags), TETHER_FIELD(pos::POSstate, reserved)
    };

    constexpr tether::Field gwstatsfields[]
    {
        TETHER_FIELD(gateway::GWstats, seq), TETHER_FIELD(gateway::GWstats, packets), TETHER_FIELD(gateway::GWstats, discarded),
        TETHER_FIELD(gateway::GWstats, clamped), TETHER_FIELD(gateway::GWstats, rejected), TETHER_FIELD(gateway::GWstats, ignored),
        TETHER_FIELD(gateway::GWstats, lost), TETHER_FIELD(gateway::GWstats, badframes), TETHER_FIELD(gateway::GWstats, notrunning)
    };

    constexpr tether::Field gwloadfields[]
    {
        TETHER_FIELD(gateway::GWload, wakes), TETHER_FIELD(gateway::GWload, wakespersecond), TETHER_FIELD(gateway::GWload, cmdframes),
        TETHER_FIELD(gateway::GWload, maxcanframes), TETHER_FIELD(gateway::GWload, maxloopus)
    };

    // the IDs that the link of the Speedgoat knows by number must be the ones of the handles
    static_assert((gateway::ids::cubeSTATUS == vCubeStatus.id) && (gateway::ids::cubeSTATE == vCubeState.id) && (gateway::ids::cubeMIT == vCubeMIT.id) &&
                  (gateway::ids::paxTORQUE == vPaxTorque.id) && (gateway::ids::motorSTATE == vMotorState.id) && (gateway::ids::gwSTATS == vGwStats.id) &&
                  (gateway::ids::motorPIDS == vMotorPids.id) && (gateway::ids::motorSETUP == vMotorSetup.id) &&
                  (gateway::ids::motorTARGET == vMotorTarget.id) && (gateway::ids::motorSTATUS == vMotorStatus.id) &&
                  (gateway::ids::posSTATE == vPosState.id),
                  "amcmj1_gwlink.h: the IDs of the variables are not the ones of dictionary.amcmj1.h");

    // the argument of OPcubeMIT: the same of the variable IDcubeBENCH, w/out seq (the operation increments it)
    constexpr tether::Field mitcmdfields[]
    {
        TETHER_FIELD(cube::MitCmd, kp), TETHER_FIELD(cube::MitCmd, kd), TETHER_FIELD(cube::MitCmd, pos),
        TETHER_FIELD(cube::MitCmd, vel), TETHER_FIELD(cube::MitCmd, torque)
    };

    // the argument of OPcubeSERVO: the same of the variable, w/out seq (the operation increments it)
    constexpr tether::Field servocmdfields[]
    {
        TETHER_FIELD(cube::ServoCmd, packet), TETHER_FIELD(cube::ServoCmd, a), TETHER_FIELD(cube::ServoCmd, b), TETHER_FIELD(cube::ServoCmd, c)
    };


 #if 0

 ---- the table of the variables

 every entry is   tether::variable(ID or handle, object, Access, "name" [, fields] [, onread])

 there are two forms. the compiler picks the one that fits the type of the object:

   a scalar, or an array of scalars:
     template<typename T>
     constexpr Variable variable(ID id, T &object, Access access, const char *name, OnRead onread = nullptr)

   a struct, w/ its fields:
     template<typename T, size_t N>
     constexpr Variable variable(ID id, T &object, Access access, const char *name, const Field (&fields)[N], OnRead onread = nullptr)

 and each one exists also w/ a typed handle tether::Var<T> in place of the ID (see below).

 - ID or handle   0x01 ... 0x9F, unique. it is what the host uses on the wire. two ways to give it:
                    a typed handle  constexpr tether::Var<T> vX {0x03};  then variable(vX, object, ...)
                                    the type T of the handle must be the type of the object, or it does not compile.
                                    the firmware that reads or writes the variable w/ sharedvariables() gives the handle too,
                                    so it cannot use a wrong type: shared().write(vX, value, ...)
                    a number        variable(0x07, object, ...)
                                    no handle: fine for a variable that only the host uses.

 - object         a global (static storage): its address must be a constant. at most 512 bytes. the table only points
                  to it. the type of the object decides the form above:
                    a scalar         bool, int8_t ... int64_t, uint8_t ... uint64_t, float, double, an enum
                    an array         of any scalar, e.g. float[3]: it is a scalar form, no fields are needed
                    a struct         standard layout, trivially copyable. it needs fields.

 - Access         RO  the host cannot set it (set -> nak). the firmware can always write it.
                  RW  the host can set it too.
                  any variable, RO or RW, can be added to the stream.

 - "name"         the name the host uses: ask<IDname>, set[+ack]<IDname, value>. [A-Za-z_][A-Za-z0-9_]*, max 28 chars, unique.

 - fields         only for a struct: a constexpr tether::Field[] built w/ TETHER_FIELD(Struct, member), one for each member,
                  in order. name, type, number of elements and offset come from the real struct, so padding is described
                  correctly and the host shows the value as {member=.., member=..}. a member must be a scalar or an array
                  of scalars (no nested struct).

 - onread         optional. a function void f(tether::ID, void *memory, uint16_t size) that TETHER calls just before reading
                  the variable for an ask or for a frame of the stream: it refreshes the object, which is then copied.
                  use it for a value that is computed when it is read: no thread has to update it. it runs in the thread
                  that reads (rpc or stream): keep it short. it works for every form, a scalar, an array or a struct.

 how the memory is accessed: a scalar of 1, 2 or 4 bytes that is aligned is lock-free, everything else is protected by a
 mutex. you never choose it: shared().read(), write(), update() do it. the same for the gateway thread and for the host.

 the six forms of this file:
   scalar, onread                 vTimeoflife   variable(vTimeoflife,  timeoflife,   Access::RO, "IDtimeoflife", refreshtimeoflife)
   scalar, no onread              vDummyUINT32  variable(vDummyUINT32, dummyUINT32,  Access::RW, "IDdummyUINT32")
   enum (a scalar)                vDummyMODE    variable(vDummyMODE,   dummyMODE,    Access::RW, "IDdummyMODE")
   array of scalars               vDummyARRAY   variable(vDummyARRAY,  dummyARRAY,   Access::RW, "IDdummyARRAY")
   struct                         vDummySTRUCT  variable(vDummySTRUCT, dummySTRUCT,  Access::RW, "IDdummySTRUCT", dummySTRUCTfields)
   struct, onread                 vDummyCLOCK   variable(vDummyCLOCK,  dummyCLOCK,   Access::RO, "IDdummyCLOCK",  dummyCLOCKfields, refreshdummyCLOCK)

 #endif

    constexpr tether::Variable variables[]
    {
        // timeoflife is a scalar object, so we use:
        // template<typename T>
        // constexpr Variable variable(ID id, T &object, Access access, const char *name, OnRead onread = nullptr)
        // note that onread = refreshtimeoflife != nullptr is called to refresh the value of timeolife when the variable is read
        tether::variable(vTimeoflife,  timeoflife,   tether::Access::RO, "IDtimeoflife", refreshtimeoflife),
        // dummyUINT32 is also a scalr so we use the above, but we dont have any onread
        tether::variable(vDummyUINT32, dummyUINT32,  tether::Access::RW, "IDdummyUINT32"),
        // dummySTRUCT is a struct, so we use:
        // template<typename T, size_t N>
        // constexpr Variable variable(ID id, T &object, Access access, const char *name, const Field (&fields)[N], OnRead onread = nullptr)
        // in here there is also const Field (&fields)[N] thta is needed to correctly access the fields         
        tether::variable(vDummySTRUCT, dummySTRUCT,  tether::Access::RW, "IDdummySTRUCT", dummySTRUCTfields),
        // similarly for the other variables that are struct 
        tether::variable(vPaxCfg,      paxcfg,       tether::Access::RO, "IDpaxCFG",      paxcfgfields),
        tether::variable(vPaxStatus,   paxstatus,    tether::Access::RO, "IDpaxSTATUS",   paxstatusfields),
        tether::variable(vPaxValue,    paxvalue,     tether::Access::RO, "IDpaxVALUE",    paxvaluefields),
        // dummyARRAY is an array of scalars, so we use the scalar form: no fields
        tether::variable(vDummyARRAY,  dummyARRAY,   tether::Access::RW, "IDdummyARRAY"),
        // dummyMODE is an enum, which is a scalar. the host sees the number
        tether::variable(vDummyMODE,   dummyMODE,    tether::Access::RW, "IDdummyMODE"),
        // dummyCLOCK is a struct w/ an onread: it is refreshed when read
        tether::variable(vDummyCLOCK,  dummyCLOCK,   tether::Access::RO, "IDdummyCLOCK",  dummyCLOCKfields, refreshdummyCLOCK),
        // the CubeMars. vCubeMIT is RO: the MIT comes from the command packets of the Speedgoat (amcmj1_gwlink.h) or from OPcubeMIT
        // (the bench), the variable holds the last one that became active
        tether::variable(vCubeCfg,     cubecfg,      tether::Access::RO, "IDcubeCFG",     cubecfgfields),
        tether::variable(vCubeStatus,  cubestatus,   tether::Access::RO, "IDcubeSTATUS",  cubestatusfields),
        tether::variable(vCubeState,   cubestate,    tether::Access::RO, "IDcubeSTATE",   cubestatefields),
        tether::variable(vCubeMIT,     cubemit,      tether::Access::RO, "IDcubeMIT",     cubemitfields),
        tether::variable(vCubeServo,   cubeservo,    tether::Access::RO, "IDcubeSERVO",   cubeservofields),
        // the link w/ the Speedgoat
        tether::variable(vCubeLimits,  cubelimits,   tether::Access::RO, "IDcubeLIMITS",  gwlimitsfields),
        tether::variable(vPaxTorque,   paxtorque,    tether::Access::RO, "IDpaxTORQUE",   paxtorquefields),
        tether::variable(vMotorState,  motorstate,   tether::Access::RO, "IDmotorSTATE",  motorstatefields),
        tether::variable(vGwStats,     gwstats,      tether::Access::RO, "IDgwSTATS",     gwstatsfields),
        tether::variable(vGwLoad,      gwload,       tether::Access::RO, "IDgwLOAD",      gwloadfields),
        // the macromotor: copies of what the Speedgoat gave (amcmj1_motdriver.h)
        tether::variable(vMotorPids,   motorpids,    tether::Access::RO, "IDmotorPIDS",   motorpidsfields),
        tether::variable(vMotorSetup,  motorsetup,   tether::Access::RO, "IDmotorSETUP",  motorsetupfields),
        tether::variable(vMotorTarget, motortarget,  tether::Access::RO, "IDmotorTARGET", motortargetfields),
        tether::variable(vMotorStatus, motorstatus,  tether::Access::RO, "IDmotorSTATUS", motorstatusfields),
        // the position sensor of the joint (amcmj1_posdriver.h)
        tether::variable(vPosState,    posstate,     tether::Access::RO, "IDposSTATE",    posstatefields),
        // the MIT of the bench: written by OPcubeMIT, which increments seq. the gateway thread sends it again every cfg.repeatms
        tether::variable(vCubeBench,   cubebench,    tether::Access::RO, "IDcubeBENCH",   cubemitfields),
        // the bench of the macromotor: the request of OPmotorPIDS / OPmotorSETUP / OPmotorMODE, its outcome (written by the gateway
        // thread), and the setpoint of OPmotorTARGET
        tether::variable(vMotorRequest, motorrequest, tether::Access::RO, "IDmotorREQUEST", motorrequestfields),
        tether::variable(vMotorReply,  motorreply,   tether::Access::RO, "IDmotorREPLY",  motorreplyfields),
        tether::variable(vMotorBench,  motorbench,   tether::Access::RO, "IDmotorBENCH",  motortargetfields),
    };

} // namespace amcmj1::vars


// ---- the operations of amcmj1. the type of the argument comes from the signature of the function, its name (or
//      the fields of its struct) from the table: tether.py shows them w/ list, so the user knows what to give.
//      an operation that fails tells why: result.fail("text") is the text of the nak
//
//      - OPmanageLED({led, on}): an example of an operation w/ a struct argument (one argument only: a struct holds more)
//      - OPgetUptime: an example of an operation w/ no argument that gives back a result
//      - OPreadRegister(address): an example of an operation w/ a scalar argument that gives back a result, or a nak
//      - OPsetMode(mode): an example of an operation w/ a scalar (an enum) argument that gives back nothing
//      - OPgetClock: an example of an operation w/ no argument that gives back a struct
//      - OPadd({a, b}): an example of an operation w/ a struct argument that gives back a scalar
//      - OPdivide({a, b}): an example of an operation w/ a struct argument that gives back a struct, or a nak
//      - OPaverage(values): an example of an operation w/ an array argument that gives back a scalar
//      - OPpaxINIT, OPpaxDEINIT, OPpaxSTART, OPpaxSTOP: they configure and run the PX3Q. they run in the rpc thread: they post
//        an event to the thread that owns the CAN and return. the ack means: request accepted

namespace amcmj1::ops {

    // the argument of OPmanageLED: an operation takes ONE argument only, so the led and the on/off go in a struct
    struct LEDcommand
    {
        embot::hw::LED led {embot::hw::LED::one};
        bool on {false};

        constexpr LEDcommand() = default;       // needed: TETHER builds an empty one and fills it from the ROP
        constexpr explicit LEDcommand(embot::hw::LED l, bool o) : led(l), on(o) {}
    };

    constexpr tether::Field ledcommandfields[]
    {
        TETHER_FIELD(LEDcommand, led), TETHER_FIELD(LEDcommand, on)
    };

    // manageLED() is executed by the rpc thread at reception of following ROP. It does not use shared data
    // run[+ack]<OPmanageLED, {led=0, on=true}>
    bool manageLED(const LEDcommand &cmd, tether::Result &result)
    { 
        // we dont use shared data
        embot::svc::theLEDmanager &leds {embot::svc::theLEDmanager::getInstance()};
        if(false == leds.initialised(cmd.led))
        {
            return result.fail("this led is not available");        // -> nak, nothing done
        }

        if(cmd.on) { leds.get(cmd.led).on(); } else { leds.get(cmd.led).off(); }
        return true;
    }

    // neeeded to access shared data.
    embot::svc::tether::SharedVariables &shared() { return embot::svc::theTETHERservice::getInstance().sharedvariables(); }

    // it posts the event to the gateway thread. false (-> nak) if the gateway thread is not running
    bool signalctrl(embot::os::Event evt, tether::Result &result)
    {
        return gateway::signal(evt) ? true : result.fail("gateway thread not running");
    }

    // paxINIT() is executed by the rpc thread at reception of following ROP. 
    // it changes shared data, so we do it w/ shared().write() that uses the required protection, in this case a mutex.
    // run[+ack]<OPpaxINIT, {canid=127, ratehz=1000}>
    // the ack means accepted: the PX3Q answers later, and IDpaxSTATUS goes busy -> initialised (or error)
    bool paxINIT(const pax::PAXcfg &cfg, tether::Result &result)
    {
        static_assert((1 == pax::canidmin) && (127 == pax::canidmax) && (4 == pax::ratemin) && (1000 == pax::ratemax), 
                      "update the text of the nak below");
        if(false == pax::valid(cfg))
        {
            return result.fail("canid in [1, 127], ratehz in [4, 1000] multiple of 4");     // -> nak, nothing stored
        }
        pax::PAXstatus st {};
        shared().read(vars::vPaxStatus, st);
        if((pax::State::running == st.state) || (pax::State::busy == st.state))
        {
            return result.fail("px3q running or busy: stop it first");
        }
        // in here we access shared data to modify it. shared().write() use the required protection, in this case a mutex 
        shared().write(vars::vPaxCfg, cfg, tether::Origin::local);  // the operation is the firmware: local
        // and then we alert the gateway thread so that can use PaxCfg
        return signalctrl(gateway::evtPAXinit, result);
    }

    bool paxDEINIT(tether::Result &result) { return signalctrl(gateway::evtPAXdeinit, result); }

    // nak at once if the PX3Q is not initialised: the gateway thread checks it again
    bool paxSTART(tether::Result &result)
    {
        pax::PAXstatus st {};
        shared().read(vars::vPaxStatus, st);
        if(pax::State::initialised != st.state)
        {
            return result.fail("px3q not initialised");
        }
        return signalctrl(gateway::evtPAXstart, result);
    }

    bool paxSTOP(tether::Result &result) 
    { 
        return signalctrl(gateway::evtPAXstop, result); 
    }

    // OPpaxENABLE: init if needed (w/ IDpaxCFG), then start: the stream of the PX3Q arrives in IDpaxTORQUE. the PX3Q acks its commands
    // later, so the ack of the operation means: request accepted. the same operation is served on the rpc socket of the gateway (5002)
    // run[+ack]<OPpaxENABLE>
    bool paxENABLE(tether::Result &result) { return signalctrl(gateway::evtPAXenable, result); }

    // OPpaxDISABLE: the stream stops. true also if the PX3Q was not running
    // run[+ack]<OPpaxDISABLE>
    bool paxDISABLE(tether::Result &result) { return signalctrl(gateway::evtPAXdisable, result); }

    // ---- the CubeMars. as for the PX3Q, the operations only post an event to the gateway thread, which owns the CAN.

    // run[+ack]<OPcubeINIT, {canid=104, repeatms=10, watchdogms=100}>
    bool cubeINIT(const cube::CUBEcfg &cfg, tether::Result &result)
    {
        static_assert((1 == cube::canidmin) && (255 == cube::canidmax) && (10 == cube::repeatmin) && (100 == cube::repeatmax) && (10000 == cube::watchdogmax),
                      "update the text of the nak below");
        if(false == cube::valid(cfg))
        {
            return result.fail("canid [1,255] repeatms [10,100] watchdogms [2*rep,10000]");     // -> nak, nothing stored
        }
        cube::CUBEstatus st {};
        shared().read(vars::vCubeStatus, st);
        if(cube::State::running == st.state)
        {
            return result.fail("cube running: stop it first");
        }
        shared().write(vars::vCubeCfg, cfg, tether::Origin::local);
        return signalctrl(gateway::evtCUBEinit, result);
    }

    bool cubeDEINIT(tether::Result &result) { return signalctrl(gateway::evtCUBEdeinit, result); }

    bool cubeSTART(tether::Result &result)
    {
        cube::CUBEstatus st {};
        shared().read(vars::vCubeStatus, st);
        if(cube::State::initialised != st.state)
        {
            return result.fail("cube not initialised");
        }
        return signalctrl(gateway::evtCUBEstart, result);
    }

    bool cubeSTOP(tether::Result &result) { return signalctrl(gateway::evtCUBEstop, result); }

    // the operations of the bench (OPcubeSERVO, OPcubeMIT) are refused while the commands socket is in use: the MIT of the
    // Speedgoat and the setpoints of the bench never mix. in use = a command frame in the last cfg.watchdogms
    bool commandsinuse()
    {
        cube::CUBEcfg cfg {};
        shared().read(vars::vCubeCfg, cfg);
        return gateway::commandsrecent(embot::core::now(), cfg.watchdogms);
    }

    // a servo packet: it becomes the setpoint that the gateway thread sends again, until the watchdog expires or OPcubeSTOP.
    // to keep the motor moving, run it again before cfg.watchdogms. IDcubeSERVO shows it. a: see cube::Servo
    // run[+ack]<OPcubeSERVO, {packet=3, a=2000, b=0, c=0}>      3: velocity in ERPM
    bool cubeSERVO(const cube::ServoCmd &cmd, tether::Result &result)
    {
        if(false == cube::valid(cmd))
        {
            return result.fail("servo packet unknown or value out of range");
        }
        cube::CUBEstatus st {};
        shared().read(vars::vCubeStatus, st);
        if(cube::State::running != st.state)
        {
            return result.fail("cube not running");
        }
        if(true == commandsinuse())
        {
            return result.fail("commands socket in use (Speedgoat)");
        }
        shared().update(vars::vCubeServo, [&cmd](cube::CUBEservo &s)
        {
            s.packet = cmd.packet; s.a = cmd.a; s.b = cmd.b; s.c = cmd.c;
            s.seq++;
        }, tether::Origin::local);
        return true;
    }

    // the MIT of the bench: as OPcubeSERVO, it becomes the setpoint that the gateway thread sends again every cfg.repeatms, until
    // the watchdog expires or OPcubeSTOP. to keep the motor moving, run it again before cfg.watchdogms. IDcubeBENCH shows it,
    // IDcubeMIT too once it is active. the values are in the units of the protocol (rad, rad/s, N*m) and must be within the
    // limits of the gateway (IDcubeLIMITS): out of them the operation is refused, nothing is clamped
    // run[+ack]<OPcubeMIT, {kp=0, kd=2, pos=0, vel=6.283, torque=0}>      a velocity of 1 turn/s
    bool cubeMIT(const cube::MitCmd &cmd, tether::Result &result)
    {
        if(false == cube::valid(cmd))
        {
            return result.fail("MIT out of the motor ranges, or NaN");
        }
        gateway::GWlimits l {};
        shared().read(vars::vCubeLimits, l);
        if((cmd.kp > l.kp) || (cmd.kd > l.kd) || (cmd.pos < -l.pos) || (cmd.pos > l.pos) || (cmd.vel < -l.vel) || (cmd.vel > l.vel) ||
           (cmd.torque < -l.torque) || (cmd.torque > l.torque))
        {
            return result.fail("MIT beyond IDcubeLIMITS");
        }
        cube::CUBEstatus st {};
        shared().read(vars::vCubeStatus, st);
        if(cube::State::running != st.state)
        {
            return result.fail("cube not running");
        }
        if(true == commandsinuse())
        {
            return result.fail("commands socket in use (Speedgoat)");
        }
        shared().update(vars::vCubeBench, [&cmd](cube::CUBEmit &m)
        {
            m.kp = cmd.kp; m.kd = cmd.kd; m.pos = cmd.pos; m.vel = cmd.vel; m.torque = cmd.torque;
            m.seq++;
        }, tether::Origin::local);
        return true;
    }

    // OPcubeENABLE: the gate opens. the motor is initialised if needed (w/ IDcubeCFG) and started: from now on the MIT of the
    // command packets goes to the CAN, except the first one. no CAN frame is sent here. the ack means: request accepted
    // run[+ack]<OPcubeENABLE>
    bool cubeENABLE(tether::Result &result) { return signalctrl(gateway::evtCUBEenable, result); }

    // OPcubeDISABLE: the gate closes and the motor gets the disable packet
    // run[+ack]<OPcubeDISABLE>
    bool cubeDISABLE(tether::Result &result) { return signalctrl(gateway::evtCUBEdisable, result); }

    // OPcubeLIMITS: the limits applied to the MIT of the command packets. only when the motor is not enabled, so that nobody
    // raises them under a running motor by mistake
    // run[+ack]<OPcubeLIMITS, {kp=25, kd=3, pos=12.56, vel=10, torque=3}>
    bool cubeLIMITS(const gateway::GWlimits &limits, tether::Result &result)
    {
        if(false == gateway::valid(limits))
        {
            return result.fail("kp [0,500] kd [0,5] pos [0,12.56] vel [0,30] torque [0,32]");    // -> nak, nothing stored
        }
        cube::CUBEstatus st {};
        shared().read(vars::vCubeStatus, st);
        if(cube::State::running == st.state)
        {
            return result.fail("cube enabled: disable it first");
        }
        shared().write(vars::vCubeLimits, limits, tether::Origin::local);
        return signalctrl(gateway::evtCUBElimits, result);
    }

    // ---- the bench of the macromotor. the macromotor belongs to the gateway thread (amcmj1_motdriver.h): the operations below
    //      only leave a request (IDmotorREQUEST) or a setpoint (IDmotorBENCH) and wake the gateway thread. the commands socket
    //      and the bench never mix: while command frames arrive (the Speedgoat) the operations are refused

    // the same window of the watchdog of the macromotor: a command frame in the last mot::watchdog means the Speedgoat drives it
    bool motorcommandsinuse()
    {
        return gateway::commandsrecent(embot::core::now(), static_cast<uint32_t>(mot::watchdog / embot::core::time1millisec));
    }

    // a request for the gateway thread: refused while the previous one is pending. the ack carries its seq: the outcome goes
    // in IDmotorREPLY w/ the same seq
    template<typename F>
    bool motorrequest(uint8_t op, F fill, tether::ResultOf<uint32_t> &result)
    {
        if(true == motorcommandsinuse())
        {
            return result.fail("commands socket in use (Speedgoat)");
        }
        mot::MOTORrequest req {};
        mot::MOTORreply rep {};
        shared().read(vars::vMotorRequest, req);
        shared().read(vars::vMotorReply, rep);
        if((0 != req.seq) && (req.seq != rep.seq))
        {
            return result.fail("busy: previous request pending");
        }
        uint32_t seq {0};
        shared().update(vars::vMotorRequest, [op, &fill, &seq](mot::MOTORrequest &r)
        {
            r.seq++;
            r.op = op;
            fill(r);
            seq = r.seq;
        }, tether::Origin::local);
        if(false == gateway::signal(gateway::evtMOTrequest))
        {
            return result.fail("gateway thread not running");
        }
        return result.set(seq);
    }

    // run[+ack]<OPmotorPIDS, {curkp=8, curki=2, curkd=0, velkp=0.5, velki=0.1, velkd=0}>   ->   ack<OPmotorPIDS, run, seq=..>
    // then IDmotorREPLY w/ that seq tells the outcome (only in idle)
    bool motorPIDS(const mot::MOTORpids &pids, tether::ResultOf<uint32_t> &result)
    {
        return motorrequest(gateway::ids::OPmotorPIDS, [&pids](mot::MOTORrequest &r) { r.load(pids); }, result);
    }

    // run[+ack]<OPmotorSETUP, {nominal=1, peak=2, overload=3, flags=1, poles=7, entlr=0, reserved=0, rotencres=4096, rotindexoff=27}>
    // then IDmotorREPLY. w/ the quad encoder the calibration follows: see the bits of IDmotorSTATE.faults
    bool motorSETUP(const mot::MOTORsetup &setup, tether::ResultOf<uint32_t> &result)
    {
        return motorrequest(gateway::ids::OPmotorSETUP, [&setup](mot::MOTORrequest &r) { r.load(setup); }, result);
    }

    // run[+ack]<OPmotorMODE, 10>   ->   0x0A speedvoltage. 0x00 idle, 0x06 current, 0x50 openloop. then IDmotorREPLY
    bool motorMODE(const mot::ControlMode &mode, tether::ResultOf<uint32_t> &result)
    {
        return motorrequest(gateway::ids::OPmotorMODE, [mode](mot::MOTORrequest &r) { r.mode = mode; }, result);
    }

    // the setpoint of the bench: the gateway thread uses it as the target of a command packet. the watchdog of the macromotor
    // wants one every mot::watchdog: run it again before. IDmotorBENCH shows it, IDmotorTARGET too once it is used
    // run[+ack]<OPmotorTARGET, {value=90, mode=10}>      90 deg/s in speedvoltage
    bool motorTARGET(const mot::TargetCmd &cmd, tether::Result &result)
    {
        if(false == std::isfinite(cmd.value))
        {
            return result.fail("value not finite");
        }
        if(true == motorcommandsinuse())
        {
            return result.fail("commands socket in use (Speedgoat)");
        }
        shared().update(vars::vMotorBench, [&cmd](mot::MOTORtarget &t)
        {
            t.value = cmd.value; t.mode = cmd.mode;
            t.seq++;
        }, tether::Origin::local);
        return signalctrl(gateway::evtMOTtarget, result);
    }

    // getUptime() has no argument and gives back a result: bool f(tether::ResultOf<R> &)
    // result.set() puts the value in the ack. it does not use shared data
    // run[+ack]<OPgetUptime>   ->   ack<OPgetUptime, run, seconds=1234>
    bool getUptime(tether::ResultOf<uint32_t> &result)
    {
        return result.set(static_cast<uint32_t>(embot::core::now() / embot::core::time1second));
    }

    // a fake device w/ 8 registers, just to give readRegister() something to read
    uint32_t registers[8] {0, 1, 2, 3, 4, 5, 6, 7};

    // readRegister() has a scalar argument and gives back a result: bool f(const A &arg, tether::ResultOf<R> &)
    // run[+ack]<OPreadRegister, 3>   ->   ack<OPreadRegister, run, value=3>
    bool readRegister(const uint8_t &address, tether::ResultOf<uint32_t> &result)
    {
        if(address >= 8)
        {
            return result.fail("address out of [0, 7]");           // -> nak<OPreadRegister, run, "address out of [0, 7]">
        }
        return result.set(registers[address]);                      // -> ack<OPreadRegister, run, value=...>
    }

    // setMode() has a scalar argument (an enum) and gives back nothing: bool f(const A &arg, tether::Result &)
    // it changes shared data, so we use shared().write(). the mode is also a variable the host can ask
    // run[+ack]<OPsetMode, 1>   ->   ack<OPsetMode, run>
    bool setMode(const dummy::DummyMODE &mode, tether::Result &result)
    {
        if(mode > dummy::DummyMODE::test)
        {
            return result.fail("mode out of [0, 2]");              // -> nak, nothing stored
        }
        shared().write(vars::vDummyMODE, mode, tether::Origin::local);
        return true;
    }

    // getClock() has no argument and gives back a struct: bool f(tether::ResultOf<R> &), w/ R a struct.
    // it reads the same variable the host can ask w/ ask<IDdummyCLOCK>: shared().read() calls its onread
    // run[+ack]<OPgetClock>   ->   ack<OPgetClock, run, {microseconds=.., seconds=..}>
    bool getClock(tether::ResultOf<dummy::DummyCLOCK> &result)
    {
        dummy::DummyCLOCK clk {};
        shared().read(vars::vDummyCLOCK, clk);
        return result.set(clk);
    }

    // the argument of OPadd and OPdivide: two numbers go in a struct
    struct Operands
    {
        int16_t a {0};
        int16_t b {0};

        constexpr Operands() = default;         // needed: TETHER builds an empty one and fills it from the ROP
        constexpr explicit Operands(int16_t x, int16_t y) : a(x), b(y) {}
    };

    constexpr tether::Field operandsfields[]
    {
        TETHER_FIELD(Operands, a), TETHER_FIELD(Operands, b)
    };

    // add() has a struct argument and gives back a scalar: bool f(const A &arg, tether::ResultOf<R> &)
    // run[+ack]<OPadd, {a=30000, b=30000}>   ->   ack<OPadd, run, sum=60000>
    bool add(const Operands &op, tether::ResultOf<int32_t> &result)
    {
        return result.set(static_cast<int32_t>(op.a) + static_cast<int32_t>(op.b));
    }

    // the result of OPdivide: a struct
    struct Division
    {
        int32_t quotient {0};
        int32_t remainder {0};

        constexpr Division() = default;         // needed: ResultOf<> builds an empty one
        constexpr explicit Division(int32_t q, int32_t r) : quotient(q), remainder(r) {}
    };

    constexpr tether::Field divisionfields[]
    {
        TETHER_FIELD(Division, quotient), TETHER_FIELD(Division, remainder)
    };

    // divide() has a struct argument and gives back a struct, or a nak
    // run[+ack]<OPdivide, {a=17, b=5}>   ->   ack<OPdivide, run, {quotient=3, remainder=2}>
    // run[+ack]<OPdivide, {a=17, b=0}>   ->   nak<OPdivide, run, "division by zero">
    bool divide(const Operands &op, tether::ResultOf<Division> &result)
    {
        if(0 == op.b)
        {
            return result.fail("division by zero");
        }
        return result.set(Division {op.a / op.b, op.a % op.b});
    }

    // average() has an array argument (an array of scalars is a scalar form) and gives back a scalar
    // run[+ack]<OPaverage, [1, 2, 6]>   ->   ack<OPaverage, run, mean=3>
    bool average(const float (&values)[3], tether::ResultOf<float> &result)
    {
        return result.set((values[0] + values[1] + values[2]) / 3.0f);
    }


 #if 0
    
 ---- the table of the operations

 every entry is   tether::operation<function>(ID, "name" [, description of the argument]) [.returns(...)]

 there are three forms, according to the argument of <function>:

   no argument:
     template<auto F>
     constexpr Operation operation(ID op, const char *name)

   a scalar argument, or an array of scalars:
     template<auto F>
     constexpr Operation operation(ID op, const char *name, const char *argname)

   a struct argument:
     template<auto F, size_t N>
     constexpr Operation operation(ID op, const char *name, const Field (&fields)[N])

 and if <function> gives back a result, the entry is completed w/ .returns(...) (see below).

 - <function>   the operation itself, given as a template argument: TETHER takes from its signature the type and
                the size of the argument and whether it gives back a result. the signature must be one of:
                  bool f(tether::Result &)                              no argument
                  bool f(const A &arg, tether::Result &)                one argument
                  bool f(tether::ResultOf<R> &)                         no argument, gives back an R
                  bool f(const A &arg, tether::ResultOf<R> &)           one argument, gives back an R
                it returns true -> ack, false -> nak. result.fail("text") puts the text in the nak (max 36 chars).
                an operation takes ONE argument: if it needs more, put them in a struct (see LEDcommand, Operands).

 - ID           0xA0 ... 0xDF, unique. it is what the host uses on the wire.

 - "name"       the name the host uses: run[+ack]<OPname, ...>. [A-Za-z_][A-Za-z0-9_]*, max 28 chars, unique.

 - description  depends on the argument A of <function>:
                  no argument       nothing:                  operation<paxSTART>(0xC3, "OPpaxSTART")
                  a scalar          its name, a const char*:  operation<readRegister>(0xC6, "OPreadRegister", "address")
                                    (bool, int8_t ... int64_t, float, double, an enum)
                  an array          of scalars: the same, its name. A is const float (&)[3] for instance:
                                      operation<average>(0xCB, "OPaverage", "values")
                  a struct          its fields, a constexpr tether::Field[] built w/ TETHER_FIELD(Struct, member),
                                    one for each member, in order: name, type and offset come from the real struct
                                    (so padding is described correctly):
                                      operation<manageLED>(0xC0, "OPmanageLED", ledcommandfields)
                                    the struct must be standard layout, trivially copyable and default
                                    constructible (so it needs a default constructor), at most 512 bytes.
                the argument must be described: if <function> has an argument and the description is missing (or the
                other way around) it does not compile.

 - .returns()   only if <function> uses ResultOf<R>: it names what the ack carries back. R is at most 36 bytes
                  R is a scalar    its name:                 operation<getUptime>(0xC5, "OPgetUptime").returns("seconds")
                                                              operation<readRegister>(0xC6, "OPreadRegister", "address").returns("value")
                  R is an array    of scalars: the same, its name
                  R is a struct    its fields, a constexpr tether::Field[] as for an argument:
                                                              operation<getClock>(0xC8, "OPgetClock").returns(vars::dummyCLOCKfields)
                the host then shows   ack<OPgetUptime, run, seconds=1234>   or   ack<OPgetClock, run, {microseconds=.., seconds=..}>
                if the function fails, result.fail("text") sends nak<OPreadRegister, run, "text"> instead (max 36 chars)
                and no result is sent.

 all the combinations, w/ an example of each in this file:
                  argument       result       function       entry
                  none           none         paxSTART       operation<paxSTART>(0xC3, "OPpaxSTART")
                  none           scalar       getUptime      operation<getUptime>(0xC5, "OPgetUptime").returns("seconds")
                  none           struct       getClock       operation<getClock>(0xC8, "OPgetClock").returns(vars::dummyCLOCKfields)
                  scalar         none         setMode        operation<setMode>(0xC7, "OPsetMode", "mode")
                  scalar         scalar       readRegister   operation<readRegister>(0xC6, "OPreadRegister", "address").returns("value")
                  array          scalar       average        operation<average>(0xCB, "OPaverage", "values").returns("mean")
                  struct         none         manageLED      operation<manageLED>(0xC0, "OPmanageLED", ledcommandfields)
                  struct         scalar       add            operation<add>(0xC9, "OPadd", operandsfields).returns("sum")
                  struct         struct       divide         operation<divide>(0xCA, "OPdivide", operandsfields).returns(divisionfields)
                  (scalar          struct       is the same as the others: the argument by its name, the result by its fields)

 the host (tether.py) needs nothing else: it reads names, types and fields from the board w/ browse and shows
 how to call every operation w/ the command `list`, e.g.  run[+ack]<OPmanageLED, {led=.., on=..}>

 here:
   OPmanageLED    argument: struct LEDcommand {led, on}   -> fields ledcommandfields
   OPpaxINIT      argument: struct pax::PAXcfg            -> fields vars::paxcfgfields (the same of IDpaxCFG)
   OPpaxDEINIT    no argument
   OPpaxSTART     no argument
   OPpaxSTOP      no argument
   OPgetUptime    no argument, gives back a uint32_t       -> .returns("seconds")
   OPreadRegister argument: uint8_t "address", gives back a uint32_t  -> .returns("value")
   OPsetMode      argument: enum dummy::DummyMODE "mode", gives back nothing
   OPgetClock     no argument, gives back a struct dummy::DummyCLOCK -> .returns(vars::dummyCLOCKfields) (the same of IDdummyCLOCK)
   OPadd          argument: struct Operands {a, b}, gives back an int32_t -> .returns("sum")
   OPdivide       argument: struct Operands {a, b}, gives back a struct Division -> .returns(divisionfields)
   OPaverage      argument: float[3] "values", gives back a float -> .returns("mean")
   OPcubeINIT     argument: struct cube::CUBEcfg          -> fields vars::cubecfgfields (the same of IDcubeCFG)
   OPcubeDEINIT   no argument
   OPcubeSTART    no argument
   OPcubeSTOP     no argument
   OPcubeSERVO    argument: struct cube::ServoCmd {packet, a, b, c} -> fields vars::servocmdfields
   OPcubeENABLE   no argument
   OPcubeDISABLE  no argument
   OPcubeLIMITS   argument: struct gateway::GWlimits {kp, kd, pos, vel, torque} -> fields vars::gwlimitsfields (the same of IDcubeLIMITS)
   OPpaxENABLE    no argument
   OPpaxDISABLE   no argument
   OPcubeMIT      argument: struct cube::MitCmd {kp, kd, pos, vel, torque} -> fields vars::mitcmdfields
   OPmotorPIDS    argument: struct mot::MOTORpids -> fields vars::motorpidsfields, gives back the seq of the request
   OPmotorSETUP   argument: struct mot::MOTORsetup -> fields vars::motorsetupfields, gives back the seq of the request
   OPmotorMODE    argument: enum mot::ControlMode "mode", gives back the seq of the request
   OPmotorTARGET  argument: struct mot::TargetCmd {value, mode} -> fields vars::targetcmdfields
   
#endif

    constexpr tether::Operation operations[]
    {
        tether::operation<manageLED>(0xC0, "OPmanageLED", ledcommandfields),
        tether::operation<paxINIT>(0xC1, "OPpaxINIT", vars::paxcfgfields),
        tether::operation<paxDEINIT>(0xC2, "OPpaxDEINIT"),
        tether::operation<paxSTART>(0xC3, "OPpaxSTART"),
        tether::operation<paxSTOP>(0xC4, "OPpaxSTOP"),
        tether::operation<getUptime>(0xC5, "OPgetUptime").returns("seconds"),
        tether::operation<readRegister>(0xC6, "OPreadRegister", "address").returns("value"),
        tether::operation<setMode>(0xC7, "OPsetMode", "mode"),
        tether::operation<getClock>(0xC8, "OPgetClock").returns(vars::dummyCLOCKfields),
        tether::operation<add>(0xC9, "OPadd", operandsfields).returns("sum"),
        tether::operation<divide>(0xCA, "OPdivide", operandsfields).returns(divisionfields),
        tether::operation<average>(0xCB, "OPaverage", "values").returns("mean"),
        tether::operation<cubeINIT>(0xCC, "OPcubeINIT", vars::cubecfgfields),
        tether::operation<cubeDEINIT>(0xCD, "OPcubeDEINIT"),
        tether::operation<cubeSTART>(0xCE, "OPcubeSTART"),
        tether::operation<cubeSTOP>(0xCF, "OPcubeSTOP"),
        tether::operation<cubeSERVO>(0xD0, "OPcubeSERVO", vars::servocmdfields),
        tether::operation<cubeENABLE>(0xD1, "OPcubeENABLE"),
        tether::operation<cubeDISABLE>(0xD2, "OPcubeDISABLE"),
        tether::operation<cubeLIMITS>(0xD3, "OPcubeLIMITS", vars::gwlimitsfields),
        tether::operation<paxENABLE>(0xD4, "OPpaxENABLE"),
        tether::operation<paxDISABLE>(0xD5, "OPpaxDISABLE"),
        // 0xD6 ... 0xD8: also on the rpc socket of the gateway (5002). 0xD9 (OPgwFAULT) only there: see dictionary.amcmj1.h
        tether::operation<motorPIDS>(gateway::ids::OPmotorPIDS, "OPmotorPIDS", vars::motorpidsfields).returns("seq"),
        tether::operation<motorSETUP>(gateway::ids::OPmotorSETUP, "OPmotorSETUP", vars::motorsetupfields).returns("seq"),
        tether::operation<motorMODE>(gateway::ids::OPmotorMODE, "OPmotorMODE", "mode").returns("seq"),
        tether::operation<cubeMIT>(0xDA, "OPcubeMIT", vars::mitcmdfields),
        tether::operation<motorTARGET>(gateway::ids::OPmotorTARGET, "OPmotorTARGET", vars::targetcmdfields),
    };

} // namespace amcmj1::ops


// ---- the dictionary. it is declared extern in dictionary.amcmj1.h, so that other files can take its address
//      in a constexpr (e.g. theTETHERservice::Config). here it is constexpr, and TETHER_VALIDATE() checks it at compile time

namespace amcmj1::dict {

    constexpr tether::Dictionary dictionary
    {
        amcmj1::vars::variables,
        amcmj1::ops::operations
    };

    TETHER_VALIDATE(dictionary);

} // namespace amcmj1::dict


// - end-of-file (leave a blank line after)----------------------------------------------------------------------------

