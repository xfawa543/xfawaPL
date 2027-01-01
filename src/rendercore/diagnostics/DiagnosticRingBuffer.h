#pragma once
// DiagnosticRingBuffer.h — Fixed-capacity ring buffer for diagnostic events
// Stores recent events in a circular buffer with automatic overwrite of old events.

#include <vector>
#include <mutex>
#include <cstdint>
#include "DiagnosticEvent.h"

namespace xraphics {
namespace diagnostics {

// Thread-safe ring buffer for diagnostic events
class DiagnosticRingBuffer {
public:
    explicit DiagnosticRingBuffer(size_t capacity)
        : capacity_(capacity), writeIndex_(0), count_(0) {
        buffer_.reserve(capacity);
        for (size_t i = 0; i < capacity; ++i) {
            buffer_.emplace_back();
        }
    }
    
    // Add an event to the ring buffer (thread-safe)
    void Push(const DiagnosticEvent& event) {
        std::lock_guard<std::mutex> lock(mutex_);
        buffer_[writeIndex_] = event;
        writeIndex_ = (writeIndex_ + 1) % capacity_;
        if (count_ < capacity_) {
            count_++;
        }
    }
    
    // Get the most recent events (thread-safe)
    // Returns events in chronological order (oldest to newest)
    size_t GetRecentEvents(std::vector<DiagnosticEvent>& out, size_t maxCount) const {
        std::lock_guard<std::mutex> lock(mutex_);
        
        size_t actualCount = std::min(maxCount, count_);
        out.clear();
        out.reserve(actualCount);
        
        if (count_ < capacity_) {
            // Buffer not yet full, events are contiguous from 0 to writeIndex_-1
            size_t startIndex = (writeIndex_ + capacity_ - actualCount) % capacity_;
            for (size_t i = 0; i < actualCount; ++i) {
                size_t index = (startIndex + i) % capacity_;
                out.push_back(buffer_[index]);
            }
        } else {
            // Buffer is full, start from writeIndex_ (oldest) and wrap around
            for (size_t i = 0; i < actualCount; ++i) {
                size_t index = (writeIndex_ + i) % capacity_;
                out.push_back(buffer_[index]);
            }
        }
        
        return actualCount;
    }
    
    // Get all events (thread-safe)
    size_t GetAllEvents(std::vector<DiagnosticEvent>& out) const {
        return GetRecentEvents(out, capacity_);
    }
    
    // Get the number of events currently stored
    size_t GetCount() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return count_;
    }
    
    // Get the maximum capacity
    size_t GetCapacity() const {
        return capacity_;
    }
    
    // Check if the buffer is full
    bool IsFull() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return count_ >= capacity_;
    }
    
    // Check if the buffer is empty
    bool IsEmpty() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return count_ == 0;
    }
    
    // Clear all events (thread-safe)
    void Clear() {
        std::lock_guard<std::mutex> lock(mutex_);
        writeIndex_ = 0;
        count_ = 0;
    }
    
    // Get events filtered by category (thread-safe)
    size_t GetEventsByCategory(std::vector<DiagnosticEvent>& out, 
                               LogCategory category, 
                               size_t maxCount) const {
        std::lock_guard<std::mutex> lock(mutex_);
        
        out.clear();
        out.reserve(std::min(maxCount, count_));
        
        size_t checked = 0;
        size_t startIndex = (writeIndex_ + capacity_ - count_) % capacity_;
        
        for (size_t i = 0; i < count_ && out.size() < maxCount; ++i) {
            size_t index = (startIndex + i) % capacity_;
            if (buffer_[index].category == category) {
                out.push_back(buffer_[index]);
            }
            checked++;
        }
        
        return out.size();
    }
    
    // Get events filtered by minimum log level (thread-safe)
    size_t GetEventsByLevel(std::vector<DiagnosticEvent>& out,
                            LogLevel minLevel,
                            size_t maxCount) const {
        std::lock_guard<std::mutex> lock(mutex_);
        
        out.clear();
        out.reserve(std::min(maxCount, count_));
        
        size_t startIndex = (writeIndex_ + capacity_ - count_) % capacity_;
        
        for (size_t i = 0; i < count_ && out.size() < maxCount; ++i) {
            size_t index = (startIndex + i) % capacity_;
            if (static_cast<uint8_t>(buffer_[index].level) >= 
                static_cast<uint8_t>(minLevel)) {
                out.push_back(buffer_[index]);
            }
        }
        
        return out.size();
    }

private:
    size_t capacity_;           // Maximum number of events
    size_t writeIndex_;         // Next write position
    size_t count_;              // Current number of events stored
    std::vector<DiagnosticEvent> buffer_;
    mutable std::mutex mutex_;  // Protects all operations
};

// Specialized ring buffer for error events (smaller capacity, always kept)
class DiagnosticErrorRingBuffer {
public:
    explicit DiagnosticErrorRingBuffer(size_t capacity = 128)
        : capacity_(capacity), writeIndex_(0), count_(0) {
        buffer_.reserve(capacity);
        for (size_t i = 0; i < capacity; ++i) {
            buffer_.emplace_back();
        }
    }
    
    // Add an error event (only if level >= ERROR)
    void PushError(const DiagnosticEvent& event) {
        if (static_cast<uint8_t>(event.level) < static_cast<uint8_t>(LogLevel::ERROR)) {
            return; // Skip non-error events
        }
        
        std::lock_guard<std::mutex> lock(mutex_);
        buffer_[writeIndex_] = event;
        writeIndex_ = (writeIndex_ + 1) % capacity_;
        if (count_ < capacity_) {
            count_++;
        }
    }
    
    // Get all error events (thread-safe)
    size_t GetAllErrors(std::vector<DiagnosticEvent>& out) const {
        std::lock_guard<std::mutex> lock(mutex_);
        
        out.clear();
        out.reserve(count_);
        
        size_t startIndex = (writeIndex_ + capacity_ - count_) % capacity_;
        
        for (size_t i = 0; i < count_; ++i) {
            size_t index = (startIndex + i) % capacity_;
            out.push_back(buffer_[index]);
        }
        
        return out.size();
    }
    
    // Get error count
    size_t GetErrorCount() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return count_;
    }
    
    // Clear all errors
    void Clear() {
        std::lock_guard<std::mutex> lock(mutex_);
        writeIndex_ = 0;
        count_ = 0;
    }

private:
    size_t capacity_;
    size_t writeIndex_;
    size_t count_;
    std::vector<DiagnosticEvent> buffer_;
    mutable std::mutex mutex_;
};

} // namespace diagnostics
} // namespace xraphics