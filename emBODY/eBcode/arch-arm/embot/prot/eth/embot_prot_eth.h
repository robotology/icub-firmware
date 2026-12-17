
/*
 * Copyright (C) 2019 iCub Tech - Istituto Italiano di Tecnologia
 * Author:  Marco Accame
 * email:   marco.accame@iit.it
*/

// - brief
//   it contains types of the eth protocol used inside icub: the rop 
//

// - include guard ----------------------------------------------------------------------------------------------------

#ifndef _EMBOT_PROT_ETH_H_
#define _EMBOT_PROT_ETH_H_

#include <cstdint>

#include "embot_core.h"
// w/ its relative path so that the projects do not need embot/net in their include paths
#include "../../net/embot_net_eth.h"


namespace embot::prot::eth {

    
    // the IP address is the one of embot::net::eth
    using IPv4 = embot::net::eth::IPaddress;

    using Endpoint = std::uint8_t;
    using Entity = std::uint8_t;
    using Index = std::uint8_t;
    using Tag = std::uint8_t;

    constexpr uint8_t none08 = 0xff;
    constexpr uint8_t unknown08 = 0xfe;

    enum class EP : uint8_t { management = 0, motioncontrol = 1, analogsensors = 2, skin = 3, max = skin, unknown = unknown08, none = none08 }; 
    static constexpr uint8_t maxValueOfEP = embot::core::tointegral(EP::max);
    
    enum class EN : uint8_t { 
        // EP::management
        mnComm = 0, mnApp = 1, mnInfo = 2, mnService = 3, mnMax = mnService,
        // EP::motioncontrol
        mcJoint = 0, mcMotor = 1, mcController = 2, mcMax = mcController,
        // EP::analogsensors
        asStrain = 0, asMais = 1, asTemperature = 2, asInertialLegacy = 3, asInertial3 = 4, asIMU = 4, asPSC = 5, asMax = asPSC,
        // EP::skin
        skSkinPatch = 0, skMax = skSkinPatch,
        // commons
        unknown = unknown08, none = none08
    }; 
    static constexpr uint8_t maxValueOfENs = embot::core::tointegral(EN::asMax);
    
    static constexpr uint8_t maxvEN = 5;
       
    using ID32 = std::uint32_t;

    constexpr ID32 getID32(EP ep, EN en, Index i, Tag t)
    {
        return ((static_cast<uint32_t>(ep) << 24) | (static_cast<uint32_t>(en) << 16) | (static_cast<uint32_t>(i&0xff) << 8) | (static_cast<uint32_t>(t&0xff) << 0));
    }

    constexpr ID32 ID32none = getID32(EP::none, EN::none, none08, none08); // 0xffffffff

    constexpr EP getEP(ID32 id32)
    {
        uint8_t x = (id32 >> 24) & 0xff;
        return ((x <= embot::core::tointegral(EP::max)) || (x == embot::core::tointegral(EP::none))) ? (static_cast<EP>(x)) : (EP::unknown);
    }

    // it uses a rom-mapped LUT
    constexpr EN getEN(ID32 id32)
    {
        EN en = EN::unknown;
        EP ep = getEP(id32);
        constexpr EN lut[maxValueOfEP+1][maxValueOfENs+1] = 
        { 
            {EN::mnComm, EN::mnApp, EN::mnInfo, EN::mnService, EN::unknown, EN::unknown}, 
            {EN::mcJoint, EN::mcMotor, EN::mcController, EN::unknown, EN::unknown, EN::unknown}, 
            {EN::asStrain, EN::asMais, EN::asTemperature, EN::asInertialLegacy, EN::asIMU, EN::asPSC},
            {EN::skSkinPatch, EN::unknown, EN::unknown, EN::unknown, EN::unknown, EN::unknown} 
        };
        if((EP::none != ep) && (EP::unknown != ep))
        {
            uint8_t x = (id32 >> 16) & 0xff;
            if(x <= maxValueOfENs)
            {
                en = lut[embot::core::tointegral(ep)][x];
            }
        }
 
        return en;
    }

    constexpr Index getIndex(ID32 id32)
    {
        return (id32 >> 8) & 0xff;
    }

    constexpr Tag getTag(ID32 id32)
    {
        return (id32) & 0xff;
    }

} // namespace embot::prot::eth {


#endif  // include-guard


// - end-of-file (leave a blank line after)----------------------------------------------------------------------------
