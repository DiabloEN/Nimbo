// Standalone native test: exercises real CoreMedia buffer layouts without asking
// for screen-recording permission or starting a capture stream.
#include "../src/screen_audio_capture_mac.mm"
#include <cstdlib>
#include <iostream>
#include <limits>

// These checks must evaluate their expressions in Release too: several create
// the CoreMedia fixture used by the later checks. Standard assert drops those
// calls entirely when NDEBUG is defined.
#define REQUIRE(expression) do { \
    if(!(expression)){ \
        std::cerr << "Check failed at line " << __LINE__ << ": " << #expression << '\n'; \
        std::exit(EXIT_FAILURE); \
    } \
} while(false)

namespace {
CMSampleBufferRef sample(bool planar,bool floating,double rate=48000){
    const size_t frames=480;
    AudioStreamBasicDescription asbd{};
    asbd.mSampleRate=rate;asbd.mFormatID=kAudioFormatLinearPCM;
    asbd.mFormatFlags=kAudioFormatFlagIsPacked|(floating?kAudioFormatFlagIsFloat:kAudioFormatFlagIsSignedInteger);
    if(planar)asbd.mFormatFlags|=kAudioFormatFlagIsNonInterleaved;
    asbd.mChannelsPerFrame=2;asbd.mBitsPerChannel=floating?32:16;asbd.mFramesPerPacket=1;
    asbd.mBytesPerFrame=(floating?4:2)*(planar?1:2);asbd.mBytesPerPacket=asbd.mBytesPerFrame;
    CMAudioFormatDescriptionRef format=nullptr;
    REQUIRE(CMAudioFormatDescriptionCreate(kCFAllocatorDefault,&asbd,0,nullptr,0,nullptr,nullptr,&format)==noErr);
    CMSampleBufferRef result=nullptr;
    REQUIRE(CMAudioSampleBufferCreateWithPacketDescriptions(kCFAllocatorDefault,nullptr,false,nullptr,nullptr,
        format,frames,kCMTimeZero,nullptr,&result)==noErr);
    std::vector<unsigned char> data(frames*2*(floating?4:2));
    for(size_t frame=0;frame<frames;++frame)for(size_t channel=0;channel<2;++channel){
        const size_t index=planar?channel*frames+frame:frame*2+channel;
        if(floating){const float value=channel?-.25f:.25f;std::memcpy(data.data()+index*4,&value,4);}
        else{const int16_t value=channel?-16384:16384;std::memcpy(data.data()+index*2,&value,2);}
    }
    struct StereoList {UInt32 count;AudioBuffer buffers[2];} buffers{};
    buffers.count=planar?2:1;
    buffers.buffers[0]={planar?1u:2u,UInt32(data.size()/(planar?2:1)),data.data()};
    if(planar)buffers.buffers[1]={1,UInt32(data.size()/2),data.data()+data.size()/2};
    REQUIRE(CMSampleBufferSetDataBufferFromAudioBufferList(result,kCFAllocatorDefault,kCFAllocatorDefault,
        kCMSampleBufferFlag_AudioBufferList_Assure16ByteAlignment,reinterpret_cast<AudioBufferList*>(&buffers))==noErr);
    REQUIRE(CMSampleBufferSetDataReady(result)==noErr);
    CFRelease(format);return result;
}
}
int main(){
    @autoreleasepool {
        auto state=std::make_shared<AudioState>();
        auto* sink=[NimboScreenAudioSink new];sink->state=state;
        for(bool planar:{false,true})for(bool floating:{false,true}){
            auto buffer=sample(planar,floating);
            state->samples.clear();
            [sink stream:nil didOutputSampleBuffer:buffer ofType:SCStreamOutputTypeAudio];
            REQUIRE(state->samples.size()==960);
            const int16_t expected=floating?8191:16383;
            for(size_t i=0;i<state->samples.size();i+=2){
                REQUIRE(state->samples[i]==expected);REQUIRE(state->samples[i+1]==-expected);
            }
            for(int i=0;i<40;++i)[sink stream:nil didOutputSampleBuffer:buffer ofType:SCStreamOutputTypeAudio];
            REQUIRE(state->samples.size()==24000);
            state->closed=true;state->samples.clear();
            [sink stream:nil didOutputSampleBuffer:buffer ofType:SCStreamOutputTypeAudio];
            REQUIRE(state->samples.empty());state->closed=false;
            CFRelease(buffer);
        }
        auto wrongRate=sample(false,true,44100);
        [sink stream:nil didOutputSampleBuffer:wrongRate ofType:SCStreamOutputTypeAudio];
        REQUIRE(state->samples.empty());CFRelease(wrongRate);
        [sink stream:nil didStopWithError:nil];REQUIRE(state->failed);
    }
    std::cout << "Screen audio: planar/interleaved Float32/Int16, bounded queue, stop, format rejection passed\n";
}
