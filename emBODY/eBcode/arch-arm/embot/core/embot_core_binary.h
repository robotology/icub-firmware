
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

#ifndef _EMBOT_CORE_BINARY_H_
#define _EMBOT_CORE_BINARY_H_

#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <climits>
#include <type_traits>
#if __cplusplus >= 202002L
#include <bit>
#endif

#include "embot_core.h"



namespace embot::core::binary::bit {
       
    // it forces 1 into pos-th bit of value
    template<typename T>
    constexpr void set(T &value, std::uint8_t pos)
    {
        if(pos >= 8*sizeof(T))
        {
            return;
        }
        value |= (static_cast<T>(1)<<pos);
    }
    
    // it forces 0 into pos-th bit of value
    template<typename T>
    void constexpr clear(T &value, std::uint8_t pos)
    {
        if(pos >= 8*sizeof(T))
        {
            return;
        }
        value &= (~(static_cast<T>(1)<<pos));
    }
    
    // it toggles the pos-th bit of value
    template<typename T>
    void constexpr toggle(T &value, std::uint8_t pos)
    {
        if(pos >= 8*sizeof(T))
        {
            return;
        }
        value ^= (static_cast<T>(1)<<pos);
    }
    
    // it returns true if the pos-th bit of value is 1
    template<typename T>
    constexpr bool check(const T value, std::uint8_t pos)
    {
        if(pos >= 8*sizeof(T))
        {
            return false;
        }
        if(value & (static_cast<T>(1)<<pos))
        {
            return true;
        }
        return false;
    } 


    // it tells how many 1 bits there are in value
    template<typename T>
    constexpr std::uint8_t count(const T value)
    {
        std::uint8_t n {0};
        // the mask removes the sign extension of the negative values. v &= (v-1) removes the lowest 1 bit
        for(std::uint64_t v = static_cast<std::uint64_t>(value) & (~std::uint64_t{0} >> (64 - 8*sizeof(T))); 0 != v; v &= (v - 1))
        {
            n++;
        }
        return n;
    }  


    template<typename T>
    constexpr std::int8_t posofmostsignificant(const T value)
    {
        int8_t p = 8*sizeof(value)-1;
        for(; p>0; p--)
        {
            if(check(value, p))
            {
                break;
            }
        }
        return p;
    }      
       
} // namespace embot::core::binary::bit {



namespace embot::core::binary::mask {
    
//    template<typename T>
//    constexpr void place(T &dst, const T val, const uint8_t shift, const uint8_t msk)
//    {
//        dst |= (msk << shift);
//    }    
    
    // it creates a mask which has `1` value in positions specified by posofonbits. 
    // T can be an int or also an enum class
    // auto mask1 = generate<uint32_t>([1, 2, 3}) 
    // auto mask2 = generate<uint32_t>({embot::hw::MOTOR::one, embot::hw::MOTOR::two})
    template<typename M, typename T>
    constexpr M generate(const std::initializer_list<T> &posofonbits)
    {
        M mask = 0;
        for(auto a : posofonbits) embot::core::binary::bit::set(mask, static_cast<uint8_t>(a));
        return mask;
    } 
             
    // it forces to 1 the bits in value which are selected by msk (where msk has bits of value 1). the other bits of value stay unchanged.
    template<typename T>
    constexpr void set(T &value, const T msk, const uint8_t shift = 0)
    {
        value |= (msk << shift);
    }
    
    // it forces to 0 the bits in value which are selected by msk (where msk has bits of value 1). the other bits of value stay unchanged.
    template<typename T>
    constexpr void clear(T &value, const T msk, const uint8_t shift = 0)
    {
        value &= (~(msk << shift));
    }
    
    // it toggles the bits in value which are selected by msk (where msk has bits of value 1). the other bits of value stay unchanged.
    template<typename T>
    constexpr void toggle(T &value, const T msk, const uint8_t shift = 0)
    {
        value ^= (msk << shift);
    }
    
    // it returns true if the bits in value which are selected by msk are all 1.
    template<typename T>
    constexpr bool check(const T value, const T msk, const uint8_t shift = 0)
    {
        const T m = static_cast<T>(msk << shift);
        return m == (value & m);
    }   
     
    template<typename M, typename T>
    constexpr M pos2mask(const T t)
    {
        return static_cast<M>(static_cast<M>(1) << static_cast<M>(t));
    } 
      
    template<typename M>
    constexpr M place(const M value, const M msk, const uint8_t shift = 0)
    {
        return ((value & msk) << shift);
    } 
    
    template<typename M>
    constexpr M extract(const M value, const M msk, const uint8_t shift = 0)
    {
        return ((value >> shift) & msk);
    }
    
    template<typename M>
    constexpr M ones(const uint8_t num)
    {
        return (0 == num) ? static_cast<M>(0) : static_cast<M>(static_cast<M>(-1) >> ((sizeof(M) * CHAR_BIT) - num));
    }  


    template <typename T>
    struct Mask
    {
        T bits {0};
        
        constexpr Mask(T b) : bits(b) {}
        constexpr Mask() = default;
        
        constexpr void load(const T &b) 
        { 
            bits = b; 
        }
        
        constexpr T get() const 
        { 
            return bits; 
        }
                
        constexpr void set(uint8_t pos)
        {
            embot::core::binary::bit::set(bits, pos);
        }
        
        constexpr bool check(uint8_t pos) const
        {
            return embot::core::binary::bit::check(bits, pos);
        }                 
    };    
    
} // namespace embot::core::binary::mask {



namespace embot::core::binary::nibble {
    
    using NIBBLE = std::uint8_t;
    
    // it convert any integer into a nibble by getting only its lowest significant 4 bits.
    template<typename T>
    constexpr NIBBLE convert(const T &value)
    {
        return static_cast<NIBBLE>(value) & 0x0f;
    }
        
    // it assign nib into the pos-th nibble of value.
    template<typename T>
    constexpr void assign(T &value, const NIBBLE nib, std::uint8_t pos)
    {
        embot::core::binary::mask::clear(value, static_cast<T>(static_cast<T>(0xf)<<(4*pos)));
        embot::core::binary::mask::set(value, static_cast<T>(static_cast<T>(nib & 0xf)<<(4*pos)));
    }
    
    template<typename T>
    constexpr NIBBLE get(const T &value, std::uint8_t pos)
    {
        return convert(value >> (4*pos));
    }

    // it puts 0x0 into the pos-th nibble of value
    template<typename T>
    constexpr void clear(T &value, std::uint8_t pos)
    {
        embot::core::binary::mask::clear(value, static_cast<T>(static_cast<T>(0xf)<<(4*pos)));
    }
    
    // it returns true if nib is equal to the pos-th nibble of value
    template<typename T>
    constexpr bool check(const T value, const NIBBLE nib, std::uint8_t pos)
    {
        return convert(nib) == get(value, pos);
    } 
       
} // namespace embot::core::binary::nibble {


namespace embot::core::binary::pair {
    
    using PAIR = std::uint8_t;
    
    // it convert any integer into a pair by getting only its lowest significant 2 bits.
    template<typename T>
    constexpr PAIR convert(const T &value)
    {
        return static_cast<PAIR>(value) & 0x03;
    }
        
    // it assign pa into the pos-th pair of value.
    template<typename T>
    constexpr void assign(T &value, const PAIR pa, std::uint8_t pos)
    {
        embot::core::binary::mask::clear(value, static_cast<T>(static_cast<T>(0x3)<<(2*pos)));
        embot::core::binary::mask::set(value, static_cast<T>(static_cast<T>(pa & 0x3)<<(2*pos)));
    }
    
    template<typename T>
    constexpr PAIR get(const T &value, std::uint8_t pos)
    {
        return convert(value >> (2*pos));
    }
    
    // it puts 0x0 into the pos-th pair of value
    template<typename T>
    constexpr void clear(T &value, std::uint8_t pos)
    {
        embot::core::binary::mask::clear(value, static_cast<T>(static_cast<T>(0x3)<<(2*pos)));
    }
    
    // it returns true if pa is equal to the pos-th pair of value
    template<typename T>
    constexpr bool check(const T value, const PAIR pa, std::uint8_t pos)
    {
        return convert(pa) == get(value, pos);
    } 
       
} // namespace embot::core::binary::pair {


namespace embot::core::binary::word {
    
    enum class Endianess: uint8_t { Little = 0, Big = 1 };
    
    // the byte order of the platform we run on. 
    // w/ C++20 we use std::endian, w/ C++17 the byte order that the compiler declares
#if defined(__cpp_lib_endian)
    constexpr bool platformislittle {std::endian::native == std::endian::little};
    constexpr bool platformisbig {std::endian::native == std::endian::big};
#elif defined(__BYTE_ORDER__) && defined(__ORDER_LITTLE_ENDIAN__) && defined(__ORDER_BIG_ENDIAN__)
    // gcc, clang, armclang
    constexpr bool platformislittle {__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__};
    constexpr bool platformisbig {__BYTE_ORDER__ == __ORDER_BIG_ENDIAN__};
#elif defined(_MSC_VER)
    // msvc targets are all little endian
    constexpr bool platformislittle {true};
    constexpr bool platformisbig {false};
#else
    #error embot::core::binary::word: cannot detect the byte order of the platform
#endif
    static_assert(platformislittle || platformisbig, "embot::core::binary::word: mixed endianess is not supported");
    
    constexpr Endianess platform {platformislittle ? Endianess::Little : Endianess::Big};
    
    // these functions move a value from / to memory w/ the requested byte order, whatever the byte order of the platform.
    // they are usable for any trivially copyable type: u8, u16, u32, u64 (and i8 ....) but also float, double, etc.
    // they are not constexpr because they access memory through a void* 
    
    template<typename T>
    void load2memory(const T value, void *memory, Endianess e = embot::core::binary::word::Endianess::Little)
    {
        static_assert(std::is_trivially_copyable_v<T>, "T must be trivially copyable");
        constexpr size_t size = sizeof(T);
        const uint8_t *src = reinterpret_cast<const uint8_t*>(&value);
        uint8_t *dst = reinterpret_cast<uint8_t*>(memory);
        const bool reverse = (e != platform);
        for(size_t i=0; i<size; i++)
        {
            dst[i] = reverse ? src[size-1-i] : src[i];
        }
    }       

    template<typename T>
    void load2value(const void *memory, T &value, Endianess e = embot::core::binary::word::Endianess::Little)
    {
        static_assert(std::is_trivially_copyable_v<T>, "T must be trivially copyable");
        constexpr size_t size = sizeof(T);
        const uint8_t *src = reinterpret_cast<const uint8_t*>(memory);
        uint8_t *dst = reinterpret_cast<uint8_t*>(&value);
        const bool reverse = (e != platform);
        for(size_t i=0; i<size; i++)
        {
            dst[i] = reverse ? src[size-1-i] : src[i];
        }
    }  

    template<typename T>
    T memory2value(const void *memory, Endianess e = embot::core::binary::word::Endianess::Little)
    {
        T value {};
        load2value(memory, value, e);
        return value;
    }      
} // namespace embot::core::binary::word {

#endif  // include-guard


// - end-of-file (leave a blank line after)----------------------------------------------------------------------------
