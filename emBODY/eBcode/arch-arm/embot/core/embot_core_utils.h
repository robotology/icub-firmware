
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

#ifndef _EMBOT_CORE_UTILS_H_
#define _EMBOT_CORE_UTILS_H_

#include <cstddef>
#include <cstdint>
#include <cstring>


namespace embot::core::utils {
    
    template<typename T>
    struct Triple
    {   // only for integral types
        T   x {0};
        T   y {0};
        T   z {0};
        constexpr Triple() = default;
        constexpr Triple(T _x, T _y, T _z) : x(_x), y(_y), z(_z) {}
        void set(T _x, T _y, T _z) { x = _x; y = _y; z = _z; }  
        void clear() { set(0, 0, 0); }
        void load(const void *littleendianmemory) { if(nullptr != littleendianmemory) { T p[3]; std::memcpy(p, littleendianmemory, sizeof(p)); set(p[0], p[1], p[2]); } }
    };     
          
    template<typename T>
    struct Quadruple
    {   // only for integral types
        T   w {0};
        T   x {0};
        T   y {0};
        T   z {0};
        constexpr Quadruple() = default;
        constexpr Quadruple(T _w, T _x, T _y, T _z) : w(_w), x(_x), y(_y), z(_z) {}
        void set(T _w, T _x, T _y, T _z) { w = _w; x = _x; y = _y; z = _z; }  
        void clear() { set(0, 0, 0, 0); }
        void load(const void *littleendianmemory) { if(nullptr != littleendianmemory) { T p[4]; std::memcpy(p, littleendianmemory, sizeof(p)); set(p[0], p[1], p[2], p[3]); } }
    };  

       
    class Storage
    {
    public:
        virtual bool isInitted() = 0;
        virtual bool isAddressValid(std::uint32_t address) = 0;
        virtual std::uint32_t getBaseAddress() = 0;
        virtual std::uint32_t getSize() = 0;   
        virtual bool fullerase() = 0;  
        virtual bool erase(std::uint32_t address, std::uint32_t size) = 0;        
        virtual bool read(std::uint32_t address, std::uint32_t size, void *data) = 0;
        virtual bool write(std::uint32_t address, std::uint32_t size, const void *data) = 0;   

        virtual ~Storage() {};    
    };     

#if 0
    ## CircularQueue
    
    A circular queue (FIFO) of T w/ the memory allocated only by init() and released only by deinit().
    S is the type of its indices and of its size.
    - it is not protected: if it is shared w/ other threads or w/ an ISR, the caller must do it.
    - it has no destructor, so that it can be used in static objects.
    
    **Note**: the C++ standard library does not have a circular queue w/ fixed capacity. 
    This template is preferable to the pattern which uses a std::vector w/ push_back() and erase(begin()), 
    because CircularQueue::pop() does not move all the other items and because CircularQueue::push() never allocates
    memory, so it can be used also inside an ISR.    
    
    ```C++
    static embot::core::utils::CircularQueue<std::uint32_t> queue {};
    
    queue.init(32);
    queue.push(1);                          // false if full
    std::uint32_t value = queue.front();    // the oldest one. only if not empty
    queue.pop();                            // it removes the oldest one
    queue.deinit();
    ```
#endif
   
    template<typename T, typename S = std::size_t>
    class CircularQueue
    {
    public:
        constexpr CircularQueue() = default;
        CircularQueue(const CircularQueue &) = delete;
        CircularQueue & operator=(const CircularQueue &) = delete;
        
        // it allocates the memory. the capacity is at least 1. if already called, it has no effect until deinit()
        void init(S capacity)
        {
            if(nullptr == _memory)
            {
                _capacity = (capacity > 0) ? capacity : static_cast<S>(1);
                _memory = new T[_capacity];
            }
        }
        
        // it releases the memory and the items are lost. after it, init() can be called again, also w/ another capacity
        void deinit()
        {
            delete[] _memory;
            _memory = nullptr;
            _capacity = 0;
            _first = 0;
            _size = 0;
        }
        
        S capacity() const { return _capacity; }
        S size() const { return _size; }
        bool empty() const { return 0 == _size; }
        bool full() const { return _size == _capacity; } // also before init() and after deinit()
        
        // the oldest item. to be called only if the queue is not empty
        const T & front() const { return _memory[_first]; }
        
        // it removes the oldest item. false if empty
        bool pop()
        {
            if(true == empty())
            {
                return false;
            }
            _first = ((_first + 1) == _capacity) ? 0 : (_first + 1);
            _size--;
            return true;
        }
        
        // it adds an item. false if full: it is the caller who decides if the oldest item must be removed w/ pop()
        bool push(const T &item)
        {
            if(true == full())
            {
                return false;
            }
            const S room = _capacity - _first; // the positions from the first item to the end of the memory
            _memory[(_size < room) ? (_first + _size) : (_size - room)] = item;
            _size++;
            return true;
        }
        
    private:
        T *_memory {nullptr};
        S _capacity {0};
        S _first {0};
        S _size {0};
    };
   
} // namespace embot::core::utils {



#endif  // include-guard


// - end-of-file (leave a blank line after)----------------------------------------------------------------------------
