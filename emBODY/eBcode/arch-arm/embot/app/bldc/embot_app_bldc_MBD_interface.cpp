
/*
 * Copyright (C) 2024 iCub Tech - Istituto Italiano di Tecnologia
 * Author:  Marco Accame
 * email:   marco.accame@iit.it
*/


// --------------------------------------------------------------------------------------------------------------------
// - public interface
// --------------------------------------------------------------------------------------------------------------------

#include "embot_app_bldc_MBD_interface.h"


// --------------------------------------------------------------------------------------------------------------------
// - external dependencies
// --------------------------------------------------------------------------------------------------------------------


#include "embot_core.h"

#include "embot_prot_can_motor_periodic.h"
#include "embot_prot_can_motor_board.h"

#include <array>

// --------------------------------------------------------------------------------------------------------------------
// - defines
// --------------------------------------------------------------------------------------------------------------------


#if defined(bldcMBDinterfaceMOCK)
    #define USE_MOCK
#endif

// --------------------------------------------------------------------------------------------------------------------
// - pimpl: private implementation (see scott meyers: item 22 of effective modern c++, item 31 of effective c++
// --------------------------------------------------------------------------------------------------------------------



#if defined(USE_MOCK)

#include "embot_app_bldc_MBD_interface_mock.h"
   
#endif

embot::app::bldc::mbd::interface::IO2 _io2 {&iterative_motion_controller_U, &iterative_motion_controller_Y}; 


namespace embot::app::bldc::mbd::interface {
    
    // the per-motor fields of the generated code are T[maxMOTORs] when the model has more than one motor 
    // and a plain T when it has only one. we access them with fieldref(field, motor), which is correct 
    // only if motor < maxMOTORs. for a plain T any index would silently alias motor 0, so every method 
    // which uses a motor index validates it first.
    constexpr bool validmotor(uint8_t motor)
    {
        return motor < maxMOTORs;
    }
    
   
    std::string to_string(const ControlModes &cm)
    {
        static constexpr size_t size {8};
        static constexpr const char * ss[size] 
        {
          "ControlModes_NotConfigured",      // Default value
          "ControlModes_Idle",
          "ControlModes_Position",
          "ControlModes_PositionDirect",
          "ControlModes_Current",
          "ControlModes_Velocity",
          "ControlModes_Voltage",
          "ControlModes_HwFaultCM"            
        };
        static constexpr const char * unk {"ControlModes_ none in MBD"};
        
        std::string s {};
        s = std::string("ControlModes: ");
        if(cm < size)
        {
            s += ss[cm];
        }
        else
        {
            s += unk;
        }
            
        return s;    
    }
    // utilities
    std::string to_string(const SupervisorInputLimits &sil)
    {
        std::string s {};
        s = std::string("SIL:") +
            ", nominal = " + std::to_string(sil.nominal) + 
            ", peak = " + std::to_string(sil.peak) +            
            " overload = " + std::to_string(sil.overload) +
            ", type = " + to_string(sil.type);
            
        return s;
    }    
    
    
    IO2& getIO2handle()
    {
        return _io2;
    }
    
    void init()
    {
        static bool _initted {false};
        
        if(true == _initted)
        {
            return;
        }
        
#if defined(USE_MOCK)
        embot::app::bldc::mbd::interface::mock::init(&_io2);
#else             
        //AMCFOC_initialize();
        embot::app::bldc::mbd::interface::MBD_initialize();
#endif   

        _initted = true;
    }
 

    void tick()
    {
#if defined(USE_MOCK)
        
        embot::app::bldc::mbd::interface::mock::process_01_input();
        embot::app::bldc::mbd::interface::mock::process_02_activity();
        embot::app::bldc::mbd::interface::mock::process_03_output();  
#else           
        //AMCFOC_step_Time_1ms();
        embot::app::bldc::mbd::interface::MBD_step();
#endif        
        // after the step: IO2 follows what the model has done
        _io2.update();
    }
    
    
    void foc(const std::vector<IO2::FOCinput> &i, std::vector<IO2::FOCoutput> &o)
    {
#if defined(USE_MOCK)
        // the mock: i is discarded and the model gets the sensors of the emulated motor instead. o is not modified:
        // no real pwm comes from the mock, so a motor attached to the board does not move
        embot::app::bldc::mbd::interface::mock::foc(i, o);
#else
        // we process at most maxMOTORs motors, even if the vectors are bigger
        const uint8_t ni = static_cast<uint8_t>(std::min<size_t>(i.size(), maxMOTORs));
        const uint8_t no = static_cast<uint8_t>(std::min<size_t>(o.size(), maxMOTORs));

        // set
        for(uint8_t n=0; n<ni; n++)
        {
            _io2.set(i[n], n);
        }

        //AMCFOC_step_FOC();
        embot::app::bldc::mbd::interface::MBD_foc();
        
        // get
        for(uint8_t n=0; n<no; n++)
        {
            _io2.get(o[n], n);
        }
#endif

    }        
    
    
    
#if 0 
    about controlmode
    
    The CAN protocol uses values such as 
    
    ```C++
    namespace embot::prot::can::motor::polling {
    enum class ControlMode : uint8_t { Idle = 0x00, Current = 0x06, ForceIdle = 0x09, SpeedVoltage = 0x0A, OpenLoop = 0x50, HWfault = 0xA0, NotConfigured = 0xB0, none = 254 };
    }
    ```
    
    but the model uses 
    ```C++
    namespace embot::app::bldc::mbd::interface {
    typedef enum {
        ControlModes_NotConfigured = 0,      // Default value
        ControlModes_Idle,              // 1 
        ControlModes_Position,          // 2
        ControlModes_PositionDirect,    // 3
        ControlModes_Current,           // 4
        ControlModes_Velocity,          // 5
        ControlModes_Voltage,           // 6
        ControlModes_HwFaultCM          // 7
    } ControlModes;
    }
    ```
    
    So, we need to map them correctly.
    
    The map to each other is:
    - ControlModes_NotConfigured    (0) <--> ControlMode::NotConfigured (176)
    - ControlModes_Idle             (1) <--> ControlMode::Idle (0) and ControlMode::ForceIdle (9) ....
    - ControlModes_Position         (2) <--> ControlMode::Idle
    - ControlModes_PositionDirect   (3) <--> ControlMode::Idle
    - ControlModes_Current          (4) <--> ControlMode::Current (6) .......
    - ControlModes_Velocity         (5) <--> ControlMode::SpeedVoltage (10) .... 
    - ControlModes_Voltage          (6) <--> ControlMode::OpenLoop (80) .....
    - ControlModes_HwFaultCM        (7) <--> ControlMode::HWfault (160) 
    and
    - ControlModes_NotConfigured    (0) <--> ControlMode::NotConfigured (176)
    - ControlModes_Idle             (1) <--> ControlMode::Idle (0) and ControlMode::ForceIdle (9)
    - ControlModes_Position         (2) <--> ControlMode::?
    - ControlModes_PositionDirect   (3) <--> ControlMode::?
    - ControlModes_Current          (4) <--> ControlMode::Current (6)
    - ControlModes_Velocity         (5) <--> ControlMode::SpeedVoltage (10)
    - ControlModes_Voltage          (6) <--> ControlMode::OpenLoop (80)
    - ControlModes_HwFaultCM        (7) <--> ControlMode::?
    
#endif


    
    // struct Converter
    

    void Converter::tocan(const embot::app::bldc::mbd::interface::ControlModes from, embot::prot::can::motor::ControlMode &to)
    {
        embot::prot::can::motor::ControlMode cm {embot::prot::can::motor::ControlMode::Idle};
        
        // w/ lookup table is quick
        
        constexpr uint8_t numOfmbd {8};
        constexpr static embot::prot::can::motor::ControlMode toCANcm[numOfmbd] =
        {
            embot::prot::can::motor::ControlMode::NotConfigured,   // ControlModes_NotConfigured = 0
            embot::prot::can::motor::ControlMode::Idle,            // ControlModes_Idle = 1
            embot::prot::can::motor::ControlMode::Position,         // ControlModes_Position = 2 
            embot::prot::can::motor::ControlMode::Idle,            // ControlModes_PositionDirect = 3 we dont have CAN boards controlled in position direct
            embot::prot::can::motor::ControlMode::Current,         // ControlModes_Current = 4 
            embot::prot::can::motor::ControlMode::SpeedVoltage,    // ControlModes_Velocity = 5 
            embot::prot::can::motor::ControlMode::OpenLoop,        // ControlModes_Voltage = 6 
            embot::prot::can::motor::ControlMode::HWfault          // ControlModes_HwFaultCM = 7            
        };
        
        uint8_t i = static_cast<uint8_t>(from);
        
        if(i<numOfmbd)
        {
            to = toCANcm[i];
        }
    }
    
    void Converter::fromcan(const embot::prot::can::motor::ControlMode from, embot::app::bldc::mbd::interface::ControlModes &to)
    {
        to = embot::app::bldc::mbd::interface::ControlModes::ControlModes_NotConfigured;
        
        struct Pair
        {
            embot::prot::can::motor::ControlMode  cmCAN {embot::prot::can::motor::ControlMode::NotConfigured};    
            embot::app::bldc::mbd::interface::ControlModes cmMBD {embot::app::bldc::mbd::interface::ControlModes::ControlModes_NotConfigured}; 
            constexpr Pair() = default; 
            constexpr Pair(embot::prot::can::motor::ControlMode c1, embot::app::bldc::mbd::interface::ControlModes c2)  : cmCAN(c1), cmMBD(c2) {}       
        };  
        
        constexpr uint8_t numOfcan {embot::prot::can::motor::ControlModeNumberOf+1};
        constexpr std::array<Pair, numOfcan> toMBDcm
        {
            Pair{embot::prot::can::motor::ControlMode::Idle,           embot::app::bldc::mbd::interface::ControlModes::ControlModes_Idle},
            Pair{embot::prot::can::motor::ControlMode::Position,       embot::app::bldc::mbd::interface::ControlModes::ControlModes_Position},
            Pair{embot::prot::can::motor::ControlMode::Current,        embot::app::bldc::mbd::interface::ControlModes::ControlModes_Current},
            Pair{embot::prot::can::motor::ControlMode::ForceIdle,      embot::app::bldc::mbd::interface::ControlModes::ControlModes_Idle},
            Pair{embot::prot::can::motor::ControlMode::SpeedVoltage,   embot::app::bldc::mbd::interface::ControlModes::ControlModes_Velocity},      
            Pair{embot::prot::can::motor::ControlMode::OpenLoop,       embot::app::bldc::mbd::interface::ControlModes::ControlModes_Voltage},
            Pair{embot::prot::can::motor::ControlMode::HWfault,        embot::app::bldc::mbd::interface::ControlModes::ControlModes_HwFaultCM},
            Pair{embot::prot::can::motor::ControlMode::NotConfigured,  embot::app::bldc::mbd::interface::ControlModes::ControlModes_NotConfigured},
            Pair{embot::prot::can::motor::ControlMode::none,           embot::app::bldc::mbd::interface::ControlModes::ControlModes_NotConfigured}             
        };
        
        // in here we loop
        for(const auto &i : toMBDcm)
        {
            if(i.cmCAN == from)
            {
                to = i.cmMBD;
                return;
            }
        }   

    }    
    
    void Converter::fromcan(const embot::prot::can::motor::CurrentLimits &from, embot::app::bldc::mbd::interface::SupervisorInputLimits &to)
    {
        // CurrentLimits is in mA, SupervisorInputLimits in A 
        to.nominal = millitoampere(from.nominal);
        to.overload = millitoampere(from.overload);
        to.peak = millitoampere(from.peak);
        to.type = ControlModes::ControlModes_NotConfigured;
    }
    
    void Converter::tocan(const embot::app::bldc::mbd::interface::SupervisorInputLimits &from, embot::prot::can::motor::CurrentLimits &to)
    {
        // CurrentInfo is in mA, SupervisorInputLimits in A 
        to.nominal = amperetomilli(from.nominal);
        to.overload = amperetomilli(from.overload);
        to.peak = amperetomilli(from.peak);
    }
    
    void Converter::fromcan(const embot::prot::can::motor::PID &from, PID &to)
    {   
        switch(from.type)
        {
            case embot::prot::can::motor::PIDtype::POS: { to.type = ControlModes_Position; } break;
            case embot::prot::can::motor::PIDtype::VEL: { to.type = ControlModes_Velocity; } break;
            case embot::prot::can::motor::PIDtype::CURR: { to.type = ControlModes_Current; } break;
            default: { to.type = ControlModes_NotConfigured; } break; 
        };            
        to.OutMax = 0;
        to.OutMin = 0;
        to.P = from.get(embot::prot::can::motor::PID::Gain::P);
        to.I = from.get(embot::prot::can::motor::PID::Gain::I);
        to.D = from.get(embot::prot::can::motor::PID::Gain::D);
        to.N = 0;
        to.I0 = 0;
        to.D0 = 0;
        to.shift_factor = from.ks;
    }
    
    void Converter::tocan(const embot::app::bldc::mbd::interface::PID &from, embot::prot::can::motor::PID &to)
    { 
        embot::prot::can::motor::PIDtype pidtype {embot::prot::can::motor::PIDtype::NONE};
        switch(from.type)
        {
            case ControlModes_Position: { pidtype = embot::prot::can::motor::PIDtype::POS;} break;
            case ControlModes_Velocity: { pidtype = embot::prot::can::motor::PIDtype::VEL;} break;
            case ControlModes_Current: { pidtype = embot::prot::can::motor::PIDtype::CURR;} break;
            default: {} break;
        }   
        to.load(pidtype, from.P, from.I, from.D, from.shift_factor);
    }    
    
    void Converter::fromcan(const embot::prot::can::motor::MotorConfig &from, embot::app::bldc::mbd::interface::MotorConfigurationExternal &to)
    {
        // flags
        to.enable_verbosity = from.check(embot::prot::can::motor::MotorConfig::Flag::verbose);
        to.has_hall_sens = from.check(embot::prot::can::motor::MotorConfig::Flag::hasHALLsensor);
        to.has_quadrature_encoder = from.check(embot::prot::can::motor::MotorConfig::Flag::hasRotorEncoder);
        to.has_speed_quadrature_encoder = from.check(embot::prot::can::motor::MotorConfig::Flag::hasSpeedEncoder);
        to.use_index = from.check(embot::prot::can::motor::MotorConfig::Flag::hasRotorEncoderIndex);
        to.has_temperature_sens = from.check(embot::prot::can::motor::MotorConfig::Flag::hasTempSensor);
        // others
        to.encoder_tolerance = from.rotEncTolerance;
        to.pole_pairs = from.motorPoles/2;
        to.rotor_encoder_resolution = from.rotorEncoderResolution;
        to.rotor_index_offset = from.rotorIndexOffset;                
    }
    
    void Converter::tocan(const embot::app::bldc::mbd::interface::MotorConfigurationExternal &from, embot::prot::can::motor::MotorConfig &to)
    {
        // flags
        to.flags = 0;
        if(from.enable_verbosity)               to.set(embot::prot::can::motor::MotorConfig::Flag::verbose);
        if(from.has_hall_sens)                  to.set(embot::prot::can::motor::MotorConfig::Flag::hasHALLsensor);
        if(from.has_quadrature_encoder)         to.set(embot::prot::can::motor::MotorConfig::Flag::hasRotorEncoder);
        if(from.has_speed_quadrature_encoder)   to.set(embot::prot::can::motor::MotorConfig::Flag::hasSpeedEncoder);
        if(from.use_index)                      to.set(embot::prot::can::motor::MotorConfig::Flag::hasRotorEncoderIndex);
        if(from.has_temperature_sens)           to.set(embot::prot::can::motor::MotorConfig::Flag::hasTempSensor);

        // others
        to.rotEncTolerance = from.encoder_tolerance;
        to.motorPoles = 2*from.pole_pairs;
        to.rotorEncoderResolution = from.rotor_encoder_resolution;
        to.rotorIndexOffset = from.rotor_index_offset;                
    }  

    void Converter::tocan(const uint8_t from, embot::prot::can::motor::board::foc::QEstate &to)
    {
        // i assume FOR NOW that they have the same format
        to.load(from);
    }  

    void Converter::tocan(const uint32_t from, embot::prot::can::motor::board::foc::MotorFaultState &to)
    {
        // i assume FOR NOW that they have the same format
        to.load(from);
    }    
    
    
    void Converter::fromcan(const int16_t from, embot::app::bldc::mbd::interface::Targets &to)
    {

        to.current = embot::prot::can::motor::periodic::Message_EMSTO2FOC_DESIRED_CURRENT::Info::transform(
                        from, 
                        embot::prot::can::motor::periodic::Message_EMSTO2FOC_DESIRED_CURRENT::Info::Type::CURRENT);

        to.voltage = embot::prot::can::motor::periodic::Message_EMSTO2FOC_DESIRED_CURRENT::Info::transform(
                        from, 
                        embot::prot::can::motor::periodic::Message_EMSTO2FOC_DESIRED_CURRENT::Info::Type::VOLTAGE);

        to.velocity = embot::prot::can::motor::periodic::Message_EMSTO2FOC_DESIRED_CURRENT::Info::transform(
                        from, 
                        embot::prot::can::motor::periodic::Message_EMSTO2FOC_DESIRED_CURRENT::Info::Type::VELOCITY);

        to.position = embot::prot::can::motor::periodic::Message_EMSTO2FOC_DESIRED_CURRENT::Info::transform(
                        from, 
                        embot::prot::can::motor::periodic::Message_EMSTO2FOC_DESIRED_CURRENT::Info::Type::POSITION);
           
    }    

    void Converter::fromcan(const embot::app::bldc::mbd::interface::MotorConfigurationExtSet &from, embot::app::bldc::mbd::interface::MotorConfigurationExtSet &to)
    {
        to = from;	
    }    
    
    // struct IO2
    
    // note: EventsList is a fifo of events whose size does not depend on the number of motors,
    // so it is not a per-motor field and we keep accessing it as an array.
    
    void IO2::event_clearall() 
    {
        memset(input->EventsList, 0, sizeof(input->EventsList));
        for(auto &i : input->EventsList)
        {
            i.event_type = EventTypes_None;
        }
        evtpos = 0;
    }
    
    
    int8_t IO2::getposofevent(embot::app::bldc::mbd::interface::EventTypes evt, uint8_t motor)
    {
        if(evtpos >= (sizeof(input->EventsList) / sizeof(ReceivedEvents)))
        {
            return -1;
        }
        
        int8_t r = evtpos;
        evtpos++;
        return r;        
    }
    
    bool IO2::addevent(const embot::app::bldc::mbd::interface::ReceivedEvents& re, uint8_t motor)
    {
        if(!validmotor(motor))
        {
            return false;
        }
        
        int8_t pos = getposofevent(re.event_type, motor);
        if(pos < 0)
        {
            return false;
        }

        input->EventsList[pos] = re;
        input->EventsList[pos].motor_id = motor; // just in case
        
        return true;
    }
    
    bool IO2::event_pushback(const embot::app::bldc::mbd::interface::ControlModes cm, uint8_t motor)
    {
        // the way we add an event it is to be clarified w/ mfussi                
        ReceivedEvents re {};                
        re.event_type = EventTypes_SetControlMode;
        re.control_mode_content = cm; 
        re.motor_id = motor;            
            
        return addevent(re, motor); 

    }
    
    bool IO2::event_pushback(const embot::app::bldc::mbd::interface::SupervisorInputLimits &limits, uint8_t motor)
    {
        // ControlModes cm = get_controlmode(motor);
        ReceivedEvents re {};                
        re.event_type = EventTypes_SetLimit;
        re.limits_content = limits;
        re.limits_content.type = get_controlmode(motor); // only in here we can know about control mode
        re.motor_id = motor; 
            
        addevent(re, motor);
        
        return true;        
    }

    bool IO2::event_pushback(const embot::app::bldc::mbd::interface::PID &pid, uint8_t motor)
    {
        //ControlModes cm = get_controlmode(motor);
        ReceivedEvents re {};                
        re.event_type = EventTypes_SetPid;
        re.pid_content = pid;
        re.motor_id = motor; 
            
        addevent(re, motor);
        
        return true;        
    }
    
    bool IO2::event_pushback(const embot::app::bldc::mbd::interface::MotorConfigurationExternal &mc, uint8_t motor)
    {
        // ControlModes cm = get_controlmode(motor);
        ReceivedEvents re {};                
        re.event_type = EventTypes_SetMotorConfig;
        re.motor_config_content = mc;
        re.motor_id = motor; 
            
        const bool added {addevent(re, motor)};

        if constexpr(qencCalibrationSignal)
        {
            // the model starts the calibration only from has_quadrature_encoder (use_index is not checked)
            if(added && validmotor(motor))
            {
                using QC = embot::prot::can::motor::board::mbd::QencCalibration;
                QencPending &qp {qencpending[motor]};
                qp.pending = (0 != mc.has_quadrature_encoder);
                qp.startfailed = false;
                qp.ticks = 0;
                qp.requested = (false == qp.pending) ? QC::none : ((-1 == mc.rotor_index_offset) ? QC::offsetSearch : QC::indexHoming);
            }
        }
        
        return true;        
    }
    

    bool IO2::event_pushback(const embot::app::bldc::mbd::interface::Targets &t, uint8_t motor)
    {
        // ControlModes cm = get_controlmode(motor);
        ReceivedEvents re {};                
        re.event_type = EventTypes_SetTarget;
        re.targets_content = t;
        // i need to adapt targets_content to the correct format. 
        re.motor_id = motor; 
            
        addevent(re, motor);   
            
        return true;        
    }
		
    bool IO2::event_pushback(const embot::app::bldc::mbd::interface::MotorConfigurationExtSet &param, uint8_t motor)
    {
        // ControlModes cm = get_controlmode(motor);
        ReceivedEvents re {};                
        re.event_type = EventTypes_SetMotorParam;
        re.motor_config_set = param;
        // i need to adapt targets_content to the correct format. 
        re.motor_id = motor; 
   
        addevent(re, motor);   
            
        return true;        
    }
    
    void IO2::set_fault(const bool pressed)
    {
        input->ExternalFlags_j.fault_button = usefault && pressed;
    }

    void IO2::set_usefault(bool on)
    {
        usefault = on;
        if(false == usefault)
        {
            input->ExternalFlags_j.fault_button = false;
        }
    }
    
    void IO2::set_controlmode(const embot::app::bldc::mbd::interface::ControlModes cm, uint8_t motor)
    {
        if(!validmotor(motor))
        {
            return;
        }
        
        fieldref(output->Flags_d, motor).control_mode = cm;
    }
 
    void IO2::set_temperature(float celsiusdegrees, uint8_t motor)
    {
        float c = celsiusdegrees;
    }
    
    void IO2::set_powersupply(float volt, uint8_t motor)
    {
        if(!validmotor(motor))
        {
            return;
        }
        
        fieldref(input->SensorData, motor).driversensors.Vcc = volt;
    }
    
    void IO2::set(const FOCinput &i, uint8_t motor)
    {
        if(!validmotor(motor))
        {
            return;
        }
        
        auto &sd = fieldref(input->SensorData, motor);
        sd.motorsensors.electrical_angle = i.electricalangle;
        sd.motorsensors.Iabc[0] = i.currents.u;
        sd.motorsensors.Iabc[1] = i.currents.v;
        sd.motorsensors.Iabc[2] = i.currents.w;
        sd.motorsensors.qencoder.rotor_angle = i.mechanicalangle;
        sd.motorsensors.hallABC = i.hall;
        sd.motorsensors.qencoder.counter = i.qenc.counter;
        sd.motorsensors.qencoder.Idx_counter = i.qenc.indexcounter;
        //sd.motorsensors.qencoder.offset = 0; // stays 0 because it is actually a value coing from motor_config message
    }
    
    void IO2::get(FOCoutput &o, uint8_t motor) const
    {
        if(!validmotor(motor))
        {
            return;
        }
        
        const auto &fo = fieldref(output->FOCOutputs_h, motor);
        o.pwm = { fo.Vabc[0], fo.Vabc[1], fo.Vabc[2] };    
    }
        
    bool IO2::get_fault() const
    {
        return input->ExternalFlags_j.fault_button;
    }
    
    ControlModes IO2::get_controlmode(uint8_t motor) const
    {
        if(!validmotor(motor))
        {
            return ControlModes_NotConfigured;
        }
        
        return fieldref(output->Flags_d, motor).control_mode;
    }

    ControlModes IO2::get_reportedcontrolmode(uint8_t motor) const
    {
        ControlModes cm {get_controlmode(motor)};
        if constexpr(qencCalibrationSignal)
        {
            // while a calibration of the quad encoder runs the supervisor uses the current mode internally: outside
            // the board stays idle (the calibration is told by the quadencoderstate). a HwFault is always told as it is
            if(validmotor(motor) && (ControlModes_Current == cm) &&
               (CalibrationTypes_None != fieldref(output->Flags_d, motor).calibration_type))
            {
                cm = ControlModes_Idle;
            }
        }
        return cm;
    }
    
#warning verifica perche' entrambi i motori mandano ..... e non va bene    
    bool IO2::get_transmit(embot::prot::can::motor::periodic::CMD cmd, uint8_t motor) const
    {
        bool r {false};
        
        if(!validmotor(motor))
        {
            return r;
        }
        
        const auto &flags = fieldref(output->Flags_d, motor);
        
        switch(cmd)
        {
            default: {} break;
                
            case embot::prot::can::motor::periodic::CMD::STATUS:
            case embot::prot::can::motor::periodic::CMD::FOC:
            {
                r = flags.enable_sending_msg_status;
                if constexpr(qencCalibrationSignal)
                {
                    // also at every tick once configured, so that the receiver sees the motor (and its calibration)
                    // also when no target arrives. the model alone sends them only in the ticks w/ a target
                    r = r || (ControlModes_NotConfigured != flags.control_mode);
                }
            } break; 
            case embot::prot::can::motor::periodic::CMD::ADDITIONAL_STATUS:
            {
                #warning TODO: verify why ADDITIONAL_STATUS is not sent.......................
                r = false;
            } break;   
            case embot::prot::can::motor::periodic::CMD::DEBUG:
            {
#if defined(DEBUG_canQENCemission)
                r = true;
#elif defined(temporaryDISABLEqencMBD)
                r = false;                
#else
                r = flags.calibration_done;
#endif                
            } break;             
        }
        
        return r;
        
    }
    
    void IO2::set(const canFOCinfo &info, uint8_t motor)
    {
        if(!validmotor(motor))
        {
            return;
        }
        
        state.messages[motor]->foc.current = info.current;
        state.messages[motor]->foc.velocity = info.velocity;
        state.messages[motor]->foc.position = info.position;
    }
    
    void IO2::get(canFOCinfo &info, uint8_t motor) const
    {
        if(!validmotor(motor))
        {
            return;
        }
        
        info.current = state.messages[motor]->foc.current;
        info.velocity = state.messages[motor]->foc.velocity;
        info.position = state.messages[motor]->foc.position;
    }
    
    
    void IO2::set(const canSTATUSinfo &info, uint8_t motor)
    {
        if(!validmotor(motor))
        {
            return;
        }
        
        set_controlmode(info.controlmode, motor);
        if constexpr(qencCalibrationSignal)
        {
            // the flags of the quad encoder go into the flags of the STATUS message of the model. the calibration bits
            // of the quadencoderstate are not stored: get() takes them from the Flags of the supervisor
            using QE = embot::prot::can::motor::board::mbd::QEstate;
            const QE qes {info.quadencoderstate};
            state.messages[motor]->status.flags.dirty = qes.check(QE::Flag::dirty);
            state.messages[motor]->status.flags.stuck = qes.check(QE::Flag::stuck);
            state.messages[motor]->status.flags.index_broken = qes.check(QE::Flag::index_broken);
            state.messages[motor]->status.flags.phase_broken = qes.check(QE::Flag::phase_broken);
            state.messages[motor]->status.flags.not_calibrated = qes.check(QE::Flag::not_calibrated) ? 1.0f : 0.0f;
            using MFS = embot::prot::can::motor::board::mbd::MotorFaultState;
            state.messages[motor]->status.flags.OverCurrentFailure = MFS{info.motorfaultstate}.check(MFS::Flag::OverCurrentFailure);
        }
        // else: the quadencoderstate (QES) is not used (see qencCalibrationSignal)
        state.messages[motor]->status.flags.ExternalFaultAsserted = get_fault();
        state.messages[motor]->status.pwm_fbk = info.pwmfeedback;

    }
    
    void IO2::get(canSTATUSinfo &info, uint8_t motor) const
    {
        if(!validmotor(motor))
        {
            return;
        }
        
        if constexpr(qencCalibrationSignal)
        {
            info.controlmode = get_reportedcontrolmode(motor);
            info.pwmfeedback = state.messages[motor]->status.pwm_fbk;

            const auto &qf {state.messages[motor]->status.flags};
            const auto &fl {fieldref(output->Flags_d, motor)};
            const bool hasqenc {0 != state.actcfg[motor]->motor.externals.has_quadrature_encoder};

            // the quad encoder, w/ the layout of embot::prot::can::motor::board::mbd::QEstate
            using QE = embot::prot::can::motor::board::mbd::QEstate;
            QE qes {0};
            if(true == qf.dirty) { qes.set(QE::Flag::dirty); }
            if(true == qf.stuck) { qes.set(QE::Flag::stuck); }
            if(true == qf.index_broken) { qes.set(QE::Flag::index_broken); }
            if(true == qf.phase_broken) { qes.set(QE::Flag::phase_broken); }
            // not calibrated: the flag of the STATUS of the model (today always 0 in SupervisorFSM_TX), or the supervisor
            // has not finished the calibration (Flags.calibration_done is false from the start, and after a
            // SET_MOTOR_CONFIG w/ the quad encoder until the calibration ends; true at once w/out the quad encoder)
            const QencPending &qp {qencpending[motor]};
            if(true == qp.pending)
            {
                // between the motor config and the real start: the calibration requested, never calibrated nor failed
                qes.set(QE::Flag::not_calibrated);
                qes.setCalibration(qp.requested);
            }
            else if(true == qp.startfailed)
            {
                // the calibration did not start
                qes.set(QE::Flag::not_calibrated);
                qes.set(QE::Flag::calibration_failed);
            }
            else
            {
                if((0.0f != qf.not_calibrated) || (false == fl.calibration_done)) { qes.set(QE::Flag::not_calibrated); }
                qes.setCalibration(toQencCalibration(fl.calibration_type));
                // failed (deduced): a motor config w/ the quad encoder, but the calibration is neither done nor in
                // progress. it covers the invalid offset of the Encoder Offset Search and the abort by a fault (and a
                // future timeout)
                if(hasqenc && (false == fl.calibration_done) && (CalibrationTypes_None == fl.calibration_type)) { qes.set(QE::Flag::calibration_failed); }
            }
            info.quadencoderstate = qes.get();

            // the faults, w/ the layout of embot::prot::can::motor::board::mbd::MotorFaultState
            using MFS = embot::prot::can::motor::board::mbd::MotorFaultState;
            MFS mfs {0};
            if(true == get_fault()) { mfs.set(MFS::Flag::ExternalFaultAsserted); }
            if(true == qf.OverCurrentFailure) { mfs.set(MFS::Flag::OverCurrentFailure); }
            info.motorfaultstate = mfs.get();
        }
        else
        {
            // the quadencoderstate (QES) is not used (see qencCalibrationSignal)
            info.controlmode = get_controlmode(motor);
            info.quadencoderstate = 0;
            info.pwmfeedback = state.messages[motor]->status.pwm_fbk;       
            embot::prot::can::motor::board::foc::MotorFaultState mfs {0};
            if(true == get_fault())
            {
                mfs.set(embot::prot::can::motor::board::foc::MotorFaultState::Flag::ExternalFaultAsserted);
            }
            info.motorfaultstate = mfs.get();
        }
        
    }   
    

    float IO2::get_temperature(uint8_t motor) const
    {
        return 66.6;
//        return fieldref(output->Estimates, motor).motor_temperature;
    } 

    void IO2::get(canDEBUGqenccalibresult &info, uint8_t motor) const   
    {
#if defined(DEBUG_canQENCemission)
        info.calibrationdone = true;
        info.offset = 255 + 3;
#elif defined(temporaryDISABLEqencMBD)
        info.calibrationdone = false;
        info.offset = 0;
#else        
        if(!validmotor(motor))
        {
            return;
        }
        
        info.calibrationdone = fieldref(get_output()->Flags_d, motor).emit_offset_calibration;
        info.offset = fieldref(get_output()->ConfigurationParameters, motor).motor.externals.rotor_index_offset;   
#endif        
    }   
    
    
    void IO2::get_current_limits(uint8_t motor, embot::app::bldc::mbd::interface::SupervisorInputLimits &cl)
    {   
        if(!validmotor(motor))
        {
            return;
        }
        
        cl.overload = state.actcfg[motor]->thresholds.motorOverloadCurrents;
        cl.peak = state.actcfg[motor]->thresholds.motorPeakCurrents;
        cl.nominal = state.actcfg[motor]->thresholds.motorNominalCurrents; 
    }
    

    void IO2::get_current_pid(uint8_t motor, PID &pid)
    {  
        if(!validmotor(motor))
        {
            return;
        }
        
        pid = state.actcfg[motor]->pids.currentPID;   
        pid.type = ControlModes_Current; // marco.accame: i use the type field to tell that the PID is a velocity / current / position        
    }    
     
    void IO2::get_velocity_pid(uint8_t motor, PID &pid)
    {
        if(!validmotor(motor))
        {
            return;
        }
        
        pid = state.actcfg[motor]->pids.velocityPID;
        pid.type = ControlModes_Velocity; // marco.accame: i use the type field to tell that the PID is a velocity / current / position
    }

    void IO2::get_pos_pid(uint8_t motor, PID &pid)
    {
        if(!validmotor(motor))
        {
            return;
        }
        
        pid = state.actcfg[motor]->pids.positionPID;
        pid.type = ControlModes_Position; // marco.accame: i use the type field to tell that the PID is a velocity / current / position
    }
    
    void IO2::get_motor_config(uint8_t motor, embot::app::bldc::mbd::interface::MotorConfigurationExternal &mc)
    {
        if(!validmotor(motor))
        {
            return;
        }
        
        mc = state.actcfg[motor]->motor.externals;
    }    
    
    ExtU_iterative_motion_controller_T * IO2::get_input() const
    {
        return input;
    }
    
    ExtY_iterative_motion_controller_T * IO2::get_output() const
    {
        return output;
    }
    

    void IO2::update()
    {
        if constexpr(qencCalibrationSignal)
        {
            for(uint8_t m=0; m<maxMOTORs; m++)
            {
                QencPending &qp {qencpending[m]};
                if(false == qp.pending)
                {
                    continue;
                }
                if(CalibrationTypes_None != fieldref(output->Flags_d, m).calibration_type)
                {
                    qp.pending = false;         // the calibration has started: from now on the Flags of the model tell
                }
                else if(++qp.ticks >= qencstarttimeout)
                {
                    qp.pending = false;         // it did not start (e.g. the model was not in idle, or in fault)
                    qp.startfailed = true;
                }
            }
        }
    }

    State& IO2::get_state()
    {
        return state;
    }      
    
} // namespace embot::app::bldc::mbd::interface {




// - end-of-file (leave a blank line after)----------------------------------------------------------------------------


