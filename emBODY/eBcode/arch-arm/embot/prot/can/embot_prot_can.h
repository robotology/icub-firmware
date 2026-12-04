/*
 * Copyright (C) 2017 iCub Facility - Istituto Italiano di Tecnologia
 * Author:  Marco Accame
 * email:   marco.accame@iit.it
 * website: www.robotcub.org
 * Permission is granted to copy, distribute, and/or modify this program
 * under the terms of the GNU General Public License, version 2 or any
 * later version published by the Free Software Foundation.
 *
 * A copy of the license can be found at
 * http://www.robotcub.org/icub/license/gpl.txt
 *
 * This program is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU General
 * Public License for more details
*/

// - include guard ----------------------------------------------------------------------------------------------------

#ifndef _EMBOT_PROT_CAN_H_
#define _EMBOT_PROT_CAN_H_

#include "embot_core.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <limits>
#include <string>
#include <type_traits>


namespace embot::prot::can {
    
    // - useful types 
    
    // these OPCs are somehow very much theoretical and not well defined in the CAN protocol.
    // i may need them to define the flow of the messages. 
    enum class OPC : uint8_t { set = 0, get = 1, reply = 2, sig = 3, none = 7 };
    
    using Address = uint8_t; // with the limitation that we use only range [0, 15]
    
    constexpr Address addrBroadcast {15};
    constexpr Address addrHost {0};
    
    constexpr bool isaddressvalid(Address a) { return a<=addrBroadcast; }
    
    // it converts a float into T w/ truncation toward zero (as static_cast<> does) but also w/ saturation, 
    // so that an out of range value never wraps around (which would also be undefined behaviour).
    // ok becomes false if the value is NaN or out of the range of T. it never sets ok to true.
    // it is used to fill the integer fields of the CAN payloads from physical values in float
    template<typename T>
    constexpr T saturate(float v, bool &ok)
    {
        static_assert(std::is_same_v<T, int16_t> || std::is_same_v<T, int32_t>, "saturate<>() supports only int16_t and int32_t");
        // v is in range if trunc(v) is in [min, max]. max+1 is exact in float for both types.
        constexpr float maxplusone = std::is_same_v<T, int16_t> ? 32768.0f : 2147483648.0f;
        if(v != v)
        {   // NaN
            ok = false; 
            return 0;
        }
        if(v >= maxplusone)
        {
            ok = false; 
            return std::numeric_limits<T>::max();
        }
        if constexpr(std::is_same_v<T, int16_t>)
        {   // -32768.5 truncates to -32768 that is in range: so the limit is min-1
            if(v <= -32769.0f) 
            {
                ok = false; 
                return std::numeric_limits<T>::min();
            }
        }
        else
        {   // min-1 is not representable in float: the float values below min are already < min-1
            if(v < -2147483648.0f) 
            {
                ok = false; 
                return std::numeric_limits<T>::min();
            }
        }
        return static_cast<T>(v);
    }
    
    // as above but w/out the information about saturation
    template<typename T>
    constexpr T saturate(float v)
    {
        bool ok {true};
        return saturate<T>(v, ok);
    }

    struct Frame            
    {
        std::uint32_t       id          {0};
        std::uint8_t        size        {0};
        std::uint8_t        filler[3]   {0};
        std::uint8_t        data[8]     {0};  
        Frame() = default;
        Frame(std::uint32_t i, std::uint8_t s, const std::uint8_t *d) : id(i), size(std::min(s, static_cast<std::uint8_t>(8))) 
        {
            if(nullptr != d) { std::memmove(data, d, size); }
        }
        constexpr Frame(std::uint32_t i, std::uint8_t s, const std::initializer_list<uint8_t> &da) : id(i), size(std::min(s, static_cast<std::uint8_t>(8))) 
        {
            uint8_t ss = std::min(size, static_cast<std::uint8_t>(da.size())); 
            uint8_t ndx = 0;
            for(const uint8_t & v : da) { if(ndx < ss) data[ndx++] = v; }
        }        
        bool copyto(uint32_t &i, uint8_t &si, uint8_t *da) const
        {
            if(nullptr != da) 
            {
                i = id; si = size; std::memmove(da, data, std::min(size, static_cast<std::uint8_t>(8)));
                return true;
            }
            return false;
        }
        void clear()
        {
            id = size = 0;
            memset(filler, 0, sizeof(filler));
            memset(data, 0, sizeof(data));
        }
        std::string to_string() const
        {
            char i[12] = {0};   // up to 8 hex digits of an extended 29-bit id + '\0'
            char d[24] = {0};
            snprintf(i, sizeof(i), "%03X", id);
            snprintf(d, sizeof(d), "%02X:%02X:%02X:%02X:%02X:%02X:%02X:%02X", 
                     data[0], data[1], data[2], data[3], data[4], data[5], data[6], data[7]);
            return std::string("[ID, size, data] = [") + i + ", " + std::to_string(size) + ", " + d + "]";
           
        }
    };
    
    static_assert(sizeof(Frame) == 16, "");

    
    enum class Board : uint8_t { mtb = 5, strain = 6, mais = 7, mtb4 = 11, strain2 = 12, rfe = 13, sg3 = 14, psc = 15, mtb4w = 16, 
                       pmc = 17, amcbldc = 18, bms = 19, mtb4c = 20, amc2c = 21, strain2c = 22, bat = 23, amcfoc2c = 24,
                       amc_mot = 21, amcfoc_mot = 24, amcmj1_mot = 25,
                       generic = 253, none = 254, unknown = 0xff };
    
    // it gives the name of a board. where two names share the same value it uses the one of the role (amc_mot, amcfoc_mot).
    // a value which is not in Board gives "Board(<n>)", so that the number is not lost
    inline std::string tostring(Board b)
    {
        struct Name { Board board; const char *name; };
        constexpr Name names[] {
            {Board::mtb, "mtb"}, {Board::strain, "strain"}, {Board::mais, "mais"}, {Board::mtb4, "mtb4"}, 
            {Board::strain2, "strain2"}, {Board::rfe, "rfe"}, {Board::sg3, "sg3"}, {Board::psc, "psc"}, 
            {Board::mtb4w, "mtb4w"}, {Board::pmc, "pmc"}, {Board::amcbldc, "amcbldc"}, {Board::bms, "bms"}, 
            {Board::mtb4c, "mtb4c"}, {Board::amc_mot, "amc_mot"}, {Board::strain2c, "strain2c"}, {Board::bat, "bat"}, 
            {Board::amcfoc_mot, "amcfoc_mot"}, {Board::amcmj1_mot, "amcmj1_mot"}, 
            {Board::generic, "generic"}, {Board::none, "none"}, {Board::unknown, "unknown"}
        };
        for(const auto &n : names)
        {
            if(n.board == b)
            {
                return n.name;
            }
        }
        return std::string("Board(") + std::to_string(static_cast<uint8_t>(b)) + ")";
    }
    
    enum class Process : uint8_t { bootloader = 0, application = 1, unknown = 0xff };
           
    struct versionOfBOOTLOADER
    {
        std::uint8_t    major {0};
        std::uint8_t    minor {0};
        versionOfBOOTLOADER() = default;
        constexpr versionOfBOOTLOADER(std::uint8_t ma, std::uint8_t mi) : major(ma), minor(mi) {}
    };
    
    struct versionOfAPPLICATION
    {
        std::uint8_t    major {0};
        std::uint8_t    minor {0};
        std::uint8_t    build {0};
        versionOfAPPLICATION() = default;
        constexpr versionOfAPPLICATION(std::uint8_t ma, std::uint8_t mi, std::uint8_t bu) : major(ma), minor(mi), build(bu) {}
    };    
    
    struct versionOfFIRMWARE
    {
        std::uint8_t    major {0};
        std::uint8_t    minor {0};
        std::uint8_t    build {0};
        constexpr versionOfFIRMWARE() = default;
        constexpr versionOfFIRMWARE(std::uint8_t ma, std::uint8_t mi, std::uint8_t bu) : major(ma), minor(mi), build(bu) {}
    };
    
    struct versionOfCANPROTOCOL
    {
        std::uint8_t    major {0};
        std::uint8_t    minor {0};
        versionOfCANPROTOCOL() = default;
        constexpr versionOfCANPROTOCOL(std::uint8_t ma, std::uint8_t mi) : major(ma), minor(mi) {}
    };   


    // more structured info for the process

    struct bootloaderInfo
    {
        embot::prot::can::Board board {embot::prot::can::Board::none};
        embot::prot::can::versionOfBOOTLOADER version {0, 0};
        embot::prot::can::Address adr {1};
        const char * definfo32 {nullptr};
        
        bootloaderInfo() = default;
        constexpr bootloaderInfo(embot::prot::can::Board b, const embot::prot::can::versionOfBOOTLOADER &v, embot::prot::can::Address a, const char *i) 
            : board(b), version(v), adr(a), definfo32(i) {}             
    };
    
    
    struct applicationInfo
    {
        embot::prot::can::versionOfAPPLICATION version {0, 0, 0};
        embot::prot::can::versionOfCANPROTOCOL protocol {0, 0};

        applicationInfo() = default;
        constexpr applicationInfo(const embot::prot::can::versionOfAPPLICATION &v, const embot::prot::can::versionOfCANPROTOCOL &p) 
            : version(v), protocol(p) {}             
    };    
    
    
    // the protocol classes 
    
    enum class Clas : uint8_t { none = 0xfe, 
                      pollingMotorControl = 0, periodicMotorControl = 1, pollingAnalogSensor = 2, 
                      periodicAnalogSensor = 3, periodicSkin = 4, periodicInertialSensor = 5, periodicBattery = 6, bootloader = 7 };
        
    // the commands in each class and the messages which manage their forming / parsing are defined in namespaces ::bootloader, ::motor etc.
      
    // utility functions for a received embot::prot::can::Frame
      
    std::uint8_t frame2sender(const embot::prot::can::Frame &frame);
    std::uint8_t frame2destination(const embot::prot::can::Frame &frame);
    bool frameis4board(const embot::prot::can::Frame &frame, const std::uint8_t boardaddress);
    
    // by these we retrieve the class and the command.
    
    Clas frame2clas(const embot::prot::can::Frame &frame);
    std::uint8_t frame2cmd(const embot::prot::can::Frame &frame);
        
    // by these we get some properties of a frame
   
    bool frameisbootloader(const embot::prot::can::Frame &frame);
    
    bool frameispolling(const embot::prot::can::Frame &frame);
    
    bool frameisperiodic(const embot::prot::can::Frame &frame);
          
    std::uint8_t frame2datasize(const embot::prot::can::Frame &frame);
    
    std::uint8_t* frame2databuffer(embot::prot::can::Frame &frame);
    const std::uint8_t* frame2databuffer(const embot::prot::can::Frame &frame);
    
       
    bool frame_set_clascmddestinationdata(embot::prot::can::Frame &frame, const Clas cls, const std::uint8_t cmd, const std::uint8_t destination, const void *data, const std::uint8_t size, const std::uint8_t mcindex = 0, bool verify = false);
        
    bool frame_set_sender(embot::prot::can::Frame &frame, std::uint8_t sender, bool verify = false);
    
    bool frame_set_size(embot::prot::can::Frame &frame, std::uint8_t size, bool verify = false);
    

    
    // this class is used for receiving but also for transmitting.
    // receiving: Message msg; msg.set(rxframe); if(msg.isvalid()) { use its data ..}
    // transmitting: Message msg; msg.set(......); if(msg.isvalid()) { use its frame }
    //
    // example of bootloader or polling messages used by a can board
    // derive a bootloaderWhateverMessage from Message.
    // use method load(frame) which calls Message::set(frame) to fill a frame in the class
    // use the Info data struct to retrieve params.
    // use bool reply(frametx) to see if a reply is needed and get the frame to transmit.
    // for the case of GET_ADDITIONAL_INFO ...  we get a vector<frame> to transmit ...
    // for the case of SET_ADDITIONAL_INFO ... we need to store data across rxframes somehow ... 
    
    
    // example of broadcast message
    // derive a braodcastASsomethingMessage from Message.
    // use method load(some values / Info&, senderaddress) to fill whatever we need and to form a frame 
    // use bool transmit(frametx) to see if a tx message is ready and use it.
    
    // we can decide which classes to use in parsing using { cls = frame2clas(frame), cmd = frame2cmd(frame) }
    
    // we can decide whcih class to use in forming because ... well we must know it.
    
    
    
    class Message
    {
    public:
        
        struct CanData
        {
            std::uint8_t            from {0};
            std::uint8_t            to {0};
            Clas                    clas {Clas::none} ;       
            std::uint8_t            cmd {0}; 
            std::uint8_t*           datainframe {nullptr};
            std::uint8_t            sizeofdatainframe {0};  
            CanData() = default;
            void reset() { from = 0; to = 0; clas = Clas::none; cmd = 0; datainframe = nullptr; sizeofdatainframe = 0; } 
        };

    public:        
        
        bool                    valid {false};
        CanData                 candata {};
        embot::prot::can::Frame canframe {};
    
              
        Message() = default;
            
        Message(const embot::prot::can::Frame &fr);
        
        // candata.datainframe points inside canframe.data of the same object, so the copy must move the pointer 
        // into the canframe of the copy. the default copy would keep it pointing inside the original object
        Message(const Message &other);
        Message& operator=(const Message &other);
           
        // it copies a received frame and it computes other data structure with it. it sets valid = true. after that, if valid == true one can use the public data structures
        void set(const embot::prot::can::Frame &fr);
        
        // it clears dat structure and sets valid = false. nobody should use its dta structures
        void clear();
        
        // it fills data structures with passed values. it creates a frame. it sets valid = true. after that, if valid == true one can use the frame for tx
        void set(std::uint8_t fr, std::uint8_t t, Clas cl, std::uint8_t cm, const void *dat, std::uint8_t siz);
        
        bool isvalid() const;                
        
    private:
        // it makes candata.datainframe point inside our canframe at the same offset it has inside other.canframe
        void rebase(const Message &other);
    };
    
    
    
    
} // namespace embot::prot::can {



namespace embot::prot::can::shared {
 
    class Message_GET_VERSION : public Message
    {
    public:
            
        struct Info
        { 
            versionOfCANPROTOCOL    requiredprotocol;      
            Info() {}
            std::string to_string() const
            {
                return std::string("get<VERSION, requiredprotocol = ") + std::to_string(requiredprotocol.major) + "." + std::to_string(requiredprotocol.minor) + ">";
            }
        };
        
        struct ReplyInfo
        {
            Board                   board;
            versionOfFIRMWARE       firmware;  
            versionOfCANPROTOCOL    protocol;
            ReplyInfo() : board(Board::unknown) {}
            std::string to_string() const
            {
                return std::string("reply<VERSION = (board = ") + embot::prot::can::tostring(board) 
                       + ", firmware = " + std::to_string(firmware.major) + "." + std::to_string(firmware.minor) + "." + std::to_string(firmware.build) 
                       + ", protocol = " + std::to_string(protocol.major) + "." + std::to_string(protocol.minor) + ")>";
            }          
        };
        
        Info info;
        
                
        Message_GET_VERSION(Clas cl, std::uint8_t cm) : cls(cl), cmd(cm) {}
            
        bool load(const embot::prot::can::Frame &inframe);
            
        bool reply(embot::prot::can::Frame &outframe, const std::uint8_t sender, const ReplyInfo &replyinfo);    
            
        protected:
            
        Clas            cls;
        std::uint8_t    cmd;                 
    }; 
    

    class Message_SET_ID : public Message
    {
        public:
            
        struct Info
        { 
            std::uint8_t    address;      
            Info() : address(0) {}
            std::string to_string() const
            {
                return std::string("set<ID = ") + std::to_string(address) + ">";
            }
        };
        
        
        Info info;
        
                
        Message_SET_ID(Clas cl, std::uint8_t cm) : cls(cl), cmd(cm) {}
            
        bool load(const embot::prot::can::Frame &inframe);
            
        bool reply();    
            
        protected:
            
        Clas            cls;
        std::uint8_t    cmd;                 
    };   
      

} // namespace embot::prot::can::shared {


namespace embot::prot::can::analog {

    enum class imuSensor : uint8_t { acc = 0, mag = 1, gyr = 2, eul = 3, qua = 4, lia = 5, grv = 6, status = 15, none = 16 };
    
    enum class posID : uint8_t { zero = 0, one = 1, two = 2, three = 3, four = 4, five = 5, six = 6, seven = 7, eight = 8, 
                                 nine = 9, ten = 10, eleven = 11, twelve = 12, thirteen = 13, fourteen = 14, all = 15 };

                                    
    enum class posTYPE : uint8_t { angleDeciDeg = 0, linearDeciMilliMeter = 1, numberof = 2, none = 14, unknown = 15 };   
    
    enum class posLABEL : uint8_t { zero = 0, one = 1, two = 2, three = 3, four = 4, five = 5, six = 6, seven = 7, eight = 8, 
                                    nine = 9, ten = 10, eleven = 11, twelve = 12, thirteen = 13, fourteen = 14, fifteen = 15 };
    
    struct posDES
    {
        posTYPE         type;               // tells if it is an angle, a linear position etc. use an enum class
        posLABEL        startlabel;         // the label of the first value stored inside data[]   
        std::uint8_t    labelsnumberof : 4; // the number of values stored inside data[]. they must have consecutive labels      
        posDES() : type(posTYPE::angleDeciDeg), startlabel(posLABEL::zero), labelsnumberof(2) {} 
        void reset() { type = posTYPE::angleDeciDeg; startlabel = posLABEL::zero; labelsnumberof = 2; }
        bool isvalid() const { if(((type == posTYPE::angleDeciDeg) || (type == posTYPE::linearDeciMilliMeter)) && (labelsnumberof>0)) { return true; } else { return false; } }        
    };  // in memory it takes 3 bytes, but in the CAN payload it is serialised by hand in 16 bits: 8 bits for type, 4 bits for startlabel, 4 bits for labelsnumberof
    
    using deciDeg = std::int16_t;
    using deciMilliMeter = std::int16_t; // +/- 32k ~= +/- 3200 mm = +/- 3.2 m
    
    float deciDeg_export(const deciDeg d); 
    deciDeg deciDeg_import(const float f);
    
    

} // namespace embot::prot::can::analog {

#endif  // include-guard


// - end-of-file (leave a blank line after)----------------------------------------------------------------------------
