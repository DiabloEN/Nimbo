#pragma once
#include <cstdint>
#include <memory>
#include <vector>

// A ScreenCaptureKit audio stream scoped to the selected application, or the
// desktop excluding Nimbo. There is deliberately no microphone fallback.
class ScreenAudioCapture final {
public:
    ScreenAudioCapture(uint32_t process, bool includeProcess);
    ~ScreenAudioCapture();
    ScreenAudioCapture(const ScreenAudioCapture&)=delete;
    ScreenAudioCapture& operator=(const ScreenAudioCapture&)=delete;
    std::vector<int16_t> read();
    template<class Submit> void submitBlocks(Submit submit){
        auto packet=read();
        remainder_.insert(remainder_.end(),packet.begin(),packet.end());
        constexpr size_t block=480*2;
        size_t sent=0;
        while(remainder_.size()-sent>=block){
            submit(std::vector<int16_t>(remainder_.begin()+sent,remainder_.begin()+sent+block));
            sent+=block;
        }
        remainder_.erase(remainder_.begin(),remainder_.begin()+sent);
    }
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    std::vector<int16_t> remainder_;
};
