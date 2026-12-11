
/*
 * Copyright (C) 2024 iCub Tech - Istituto Italiano di Tecnologia
 * Author:  Marco Accame
 * email:   marco.accame@iit.it
*/

// - include guard ----------------------------------------------------------------------------------------------------

#ifndef __EMBOT_PROT_CAN_MOTOR_BOARD_H_
#define __EMBOT_PROT_CAN_MOTOR_BOARD_H_

#include "embot_core.h"
#include "embot_core_binary.h"
#include "embot_prot_can.h"
#include "embot_prot_can_motor.h"

#include <cstring>
#include <initializer_list>
#include <string>


#if 0

## The namespace `embot::prot::can::motor::board`

It holds definition of dat structures used in `embot::prot::can::motor::periodic` or `embot::prot::can::motor::polling`
that depends on a specific board. 

It may be the case of the field `embot::prot::can::motor::periodic::Message_STATUS::motorfaultstate` that is a 32 bit mask
that contains information that may be heavily related to a specific board. 

At date of 30 Sept 2024, this mask is used mainly but the `foc` board, so we have defined a specific 
`embot::prot::can::motor::board::foc::MotorFaultState` implementation for it.


The other boards `amcbldc`, `amc.motor`, `amcfoc.mot` use only its `.ExternalFaultAsserted` field because they dont 
have the same chips, so for now they may share the same implementation.

At date of 11 Dec 2026 we add `embot::prot::can::motor::board::mbd` for the boards that run the code generated from
the MBD models and C++ communication wrapper ( `amcfoc`, `amcmj1`). It has its own `QEstate`, which also tells the state of the
calibration of the quad encoder (Encoder Offset Search / Encoder Index Homing), and its own `MotorFaultState` w/ only
the flags that the MBD code sets. The receiver of a Message_STATUS chooses the `foc` or the `mbd` layout from the
board that sent it (and from its protocol version). The bits that the two layouts have in common keep the same
position, so a receiver that still uses `foc` reads them correctly.





#endif

namespace embot::prot::can::motor::board  {
    
    
    // in here we define content that depends on the board.
    // for instance to fill a flag mask that has values that heavily depend on the board.
    
    namespace foc {   
   
        // for the foc board, use the following to manage Message_STATUS::Info::quadencoderstate 
        struct QEstate : embot::core::binary::mask::Mask<uint8_t>
        {
            #if 0
                 pos:   76543210
                vals:   ---CPISD
            #endif         
            enum class Flag : uint8_t
            {
                dirty                   = 0,
                stuck                   = 1,
                index_broken            = 2,
                phase_broken            = 3,
                not_calibrated          = 4
            };
            
            constexpr QEstate() = default;
            constexpr QEstate(uint8_t m) : embot::core::binary::mask::Mask<uint8_t>(m) {}
                
            constexpr QEstate(const std::initializer_list<Flag> &flags) : embot::core::binary::mask::Mask<uint8_t>(0) 
            {
                for(const auto &f : flags) set(f);        
            }
                                
            constexpr void set(Flag f)
            {
                embot::core::binary::mask::Mask<uint8_t>::set(embot::core::tointegral(f));
            }
            
            constexpr bool check(Flag f) const
            {
                return embot::core::binary::mask::Mask<uint8_t>::check(embot::core::tointegral(f));
            }     
        };        


        // for the foc board, use the following to manage Message_STATUS::Info::motorfaultstate 
        // from eOmc_motorFaultState_t
      
        // flags used by the board 2foc to express its fault state
        // they are in this strange order because for their first implementation it was used rhe  
        // struct eOmc_motorFaultState_t w/ bitfields that align like that    
        struct MotorFaultState : embot::core::binary::mask::Mask<uint32_t>
        {
            // contains the position of the flags inside a uint32_t mask in little endian ordering
            // as the boatd 2foc uses
            enum class Flag : uint8_t
            {
                // they end up in B0
                ExternalFaultAsserted   = 7,
                UnderVoltageFailure     = 6,
                OverVoltageFailure      = 5,
                OverCurrentFailure      = 4,
                DHESInvalidValue        = 3,
                AS5045CSumError         = 2,
                DHESInvalidSequence     = 1,
                CANInvalidProtocol      = 0,
                // they end up in B1
                CAN_BufferOverRun       = 15,
                SetpointExpired         = 14,
                CAN_TXIsPasv            = 13,
                CAN_RXIsPasv            = 12,
                CAN_IsWarnTX            = 11,
                CAN_IsWarnRX            = 10,
                OverHeatingFailure      = 9,
                unused                  = 8,
                // they end up in B2
                ADCCalFailure           = 23, 
                I2TFailure              = 22,                     
                EMUROMFault             = 21,
                EMUROMCRCFault          = 20,
                EncoderFault            = 19,
                FirmwareSPITimingError  = 18,		
                AS5045CalcError         = 17,
                FirmwarePWMFatalError   = 16,
                // they end up in B3
                CAN_TXWasPasv           = 31,
                CAN_RXWasPasv           = 30,
                CAN_RTRFlagActive       = 29,
                CAN_WasWarn             = 28,
                CAN_DLCError            = 27,
                SiliconRevisionFault    = 26,
                PositionLimitUpper      = 25, 
                PositionLimitLower      = 24
            };
                                
            constexpr MotorFaultState() = default;
            constexpr MotorFaultState(uint32_t m) : embot::core::binary::mask::Mask<uint32_t>(m) {}
            constexpr MotorFaultState(const std::initializer_list<Flag> &flags) : embot::core::binary::mask::Mask<uint32_t>(0) 
            {
                for(const auto &f : flags) set(f);        
            }   
            
            constexpr void set(Flag f)
            {
                embot::core::binary::mask::Mask<uint32_t>::set(embot::core::tointegral(f));
            }
            
            constexpr bool check(Flag f) const
            {
                return embot::core::binary::mask::Mask<uint32_t>::check(embot::core::tointegral(f));
            }            
        };   
    
    } //     namespace foc {   


    namespace mbd {

        // the calibration of the quad encoder, started by a SET_MOTOR_CONFIG w/ MotorConfig::Flag::hasRotorEncoder:
        // - offsetSearch: Encoder Offset Search, w/ MotorConfig::rotorIndexOffset = -1. it finds the offset (the
        //                 mechanical angle, from the encoder index, where the electrical angle is 0). typically done
        //                 once per motor
        // - indexHoming:  Encoder Index Homing, w/ MotorConfig::rotorIndexOffset >= 0. it moves the rotor until the
        //                 encoder index, then the given offset is applied. done at every motor config
        enum class QencCalibration : uint8_t { none = 0, offsetSearch = 1, indexHoming = 2 };

        constexpr const char * tostring(QencCalibration c)
        {
            return (QencCalibration::offsetSearch == c) ? "offsetSearch" :
                   ((QencCalibration::indexHoming == c) ? "indexHoming" : "none");
        }

        // use it to manage Message_STATUS::Info::quadencoderstate of the boards which run the MBD code
        struct QEstate : embot::core::binary::mask::Mask<uint8_t>
        {
            #if 0
                 pos:   76543210
                vals:   FCCNPISD
                        D: dirty, S: stuck, I: index_broken, P: phase_broken, N: not_calibrated (as in foc)
                        CC: the calibration in progress (QencCalibration), F: calibration_failed
            #endif

            enum class Flag : uint8_t
            {
                dirty                   = 0,
                stuck                   = 1,
                index_broken            = 2,
                phase_broken            = 3,
                not_calibrated          = 4,    // the position of the rotor is not valid yet
                calibration_failed      = 7     // the last calibration of the quad encoder failed
            };

            static constexpr uint8_t calibrationpos {5};
            static constexpr uint8_t calibrationmask {0x3};

            constexpr QEstate() = default;
            constexpr QEstate(uint8_t m) : embot::core::binary::mask::Mask<uint8_t>(m) {}

            constexpr QEstate(const std::initializer_list<Flag> &flags) : embot::core::binary::mask::Mask<uint8_t>(0)
            {
                for(const auto &f : flags) set(f);
            }

            constexpr void set(Flag f)
            {
                embot::core::binary::mask::Mask<uint8_t>::set(embot::core::tointegral(f));
            }

            constexpr bool check(Flag f) const
            {
                return embot::core::binary::mask::Mask<uint8_t>::check(embot::core::tointegral(f));
            }

            constexpr void setCalibration(QencCalibration c)
            {
                const uint8_t m {static_cast<uint8_t>(calibrationmask << calibrationpos)};
                const uint8_t v {static_cast<uint8_t>((embot::core::tointegral(c) & calibrationmask) << calibrationpos)};
                load(static_cast<uint8_t>((get() & static_cast<uint8_t>(~m)) | v));
            }

            constexpr QencCalibration getCalibration() const
            {
                const uint8_t v {static_cast<uint8_t>((get() >> calibrationpos) & calibrationmask)};
                return (v > embot::core::tointegral(QencCalibration::indexHoming)) ? QencCalibration::none : static_cast<QencCalibration>(v);
            }

            std::string to_string() const
            {
                std::string r {"QE{"};
                if(check(Flag::dirty))              { r += "dirty "; }
                if(check(Flag::stuck))              { r += "stuck "; }
                if(check(Flag::index_broken))       { r += "index_broken "; }
                if(check(Flag::phase_broken))       { r += "phase_broken "; }
                if(check(Flag::not_calibrated))     { r += "not_calibrated "; }
                if(check(Flag::calibration_failed)) { r += "calibration_failed "; }
                r += std::string("calibration = ") + tostring(getCalibration()) + "}";
                return r;
            }
        };

        // use it to manage Message_STATUS::Info::motorfaultstate of the boards which run the MBD code. it has only
        // the flags that the MBD code sets, at the same positions as in foc::MotorFaultState
        struct MotorFaultState : embot::core::binary::mask::Mask<uint32_t>
        {
            enum class Flag : uint8_t
            {
                OverCurrentFailure      = 4,
                ExternalFaultAsserted   = 7
            };

            constexpr MotorFaultState() = default;
            constexpr MotorFaultState(uint32_t m) : embot::core::binary::mask::Mask<uint32_t>(m) {}
            constexpr MotorFaultState(const std::initializer_list<Flag> &flags) : embot::core::binary::mask::Mask<uint32_t>(0)
            {
                for(const auto &f : flags) set(f);
            }

            constexpr void set(Flag f)
            {
                embot::core::binary::mask::Mask<uint32_t>::set(embot::core::tointegral(f));
            }

            constexpr bool check(Flag f) const
            {
                return embot::core::binary::mask::Mask<uint32_t>::check(embot::core::tointegral(f));
            }

            std::string to_string() const
            {
                std::string r {"MFS{"};
                if(check(Flag::ExternalFaultAsserted))  { r += "ExternalFaultAsserted "; }
                if(check(Flag::OverCurrentFailure))     { r += "OverCurrentFailure "; }
                if(' ' == r.back()) { r.pop_back(); }
                r += "}";
                return r;
            }
        };

    } // namespace mbd {

} // namespace embot::prot::can::motor::board {


          
    
    
 
#endif  // include-guard


// - end-of-file (leave a blank line after)----------------------------------------------------------------------------
