#include "screen_audio_capture_mac.h"
#import <ScreenCaptureKit/ScreenCaptureKit.h>
#import <CoreMedia/CoreMedia.h>
#import <AudioToolbox/AudioToolbox.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <mutex>
#include <stdexcept>

namespace {
struct AudioState {
    std::mutex mutex;
    std::vector<int16_t> samples;
    bool closed=false,failed=false;
};
struct Completion {
    dispatch_semaphore_t ready=dispatch_semaphore_create(0);
    bool ok=false;
};
void wait(const std::shared_ptr<Completion>& state){
    if(dispatch_semaphore_wait(state->ready,dispatch_time(DISPATCH_TIME_NOW,5*NSEC_PER_SEC))!=0 || !state->ok)
        throw std::runtime_error("macOS screen audio capture unavailable");
}
}

@interface NimboScreenAudioSink : NSObject <SCStreamOutput,SCStreamDelegate> {
@public
    std::shared_ptr<AudioState> state;
}
@end
@implementation NimboScreenAudioSink
- (void)stream:(SCStream*)stream didStopWithError:(NSError*)error {
    (void)stream;(void)error;
    std::lock_guard lock(state->mutex);
    state->failed=true;
}
- (void)stream:(SCStream*)stream didOutputSampleBuffer:(CMSampleBufferRef)sample ofType:(SCStreamOutputType)type {
    (void)stream;
    if(type!=SCStreamOutputTypeAudio || !CMSampleBufferDataIsReady(sample))return;
    const auto* format=CMAudioFormatDescriptionGetStreamBasicDescription(CMSampleBufferGetFormatDescription(sample));
    if(!format || format->mFormatID!=kAudioFormatLinearPCM || format->mSampleRate!=48000 ||
       format->mChannelsPerFrame!=2 || (format->mBitsPerChannel!=16 && format->mBitsPerChannel!=32))return;
    size_t bytes=0;
    if(CMSampleBufferGetAudioBufferListWithRetainedBlockBuffer(sample,&bytes,nullptr,0,nullptr,nullptr,0,nullptr)!=noErr)return;
    std::vector<unsigned char> storage(bytes);
    auto* list=reinterpret_cast<AudioBufferList*>(storage.data());
    CMBlockBufferRef block=nullptr;
    if(CMSampleBufferGetAudioBufferListWithRetainedBlockBuffer(sample,nullptr,list,bytes,
       kCFAllocatorDefault,kCFAllocatorDefault,kCMSampleBufferFlag_AudioBufferList_Assure16ByteAlignment,&block)!=noErr)return;
    const auto frames=CMSampleBufferGetNumSamples(sample);
    const bool planar=(format->mFormatFlags&kAudioFormatFlagIsNonInterleaved)!=0;
    const bool floating=(format->mFormatFlags&kAudioFormatFlagIsFloat)!=0;
    if((planar && list->mNumberBuffers<2) || (!planar && list->mNumberBuffers<1)){
        if(block)CFRelease(block);return;
    }
    std::vector<int16_t> pcm(size_t(frames)*2);
    for(CMItemCount i=0;i<frames;++i)for(size_t channel=0;channel<2;++channel){
        const auto& buffer=list->mBuffers[planar?channel:0];
        const size_t offset=(planar?size_t(i):size_t(i)*2+channel)*(format->mBitsPerChannel/8);
        if(!buffer.mData || offset+format->mBitsPerChannel/8>buffer.mDataByteSize)continue;
        const auto* src=static_cast<const unsigned char*>(buffer.mData)+offset;
        float value=0;
        if(floating && format->mBitsPerChannel==32)std::memcpy(&value,src,4);
        else if(format->mBitsPerChannel==16){int16_t v;std::memcpy(&v,src,2);value=v/32768.f;}
        else {int32_t v;std::memcpy(&v,src,4);value=float(v/2147483648.0);}
        pcm[size_t(i)*2+channel]=std::isfinite(value)?int16_t(std::clamp(value,-1.f,1.f)*32767):0;
    }
    if(block)CFRelease(block);
    std::lock_guard lock(state->mutex);
    if(state->closed)return;
    // Bound a stalled sender to 250 ms; never retain an unbounded audio history.
    constexpr size_t maximum=48000*2/4;
    if(pcm.size()>maximum)pcm.erase(pcm.begin(),pcm.end()-maximum);
    if(state->samples.size()+pcm.size()>maximum)
        state->samples.erase(state->samples.begin(),state->samples.begin()+state->samples.size()+pcm.size()-maximum);
    state->samples.insert(state->samples.end(),pcm.begin(),pcm.end());
}
@end

struct ScreenAudioCapture::Impl {
    std::shared_ptr<AudioState> state=std::make_shared<AudioState>();
    SCStream* stream=nil;
    NimboScreenAudioSink* sink=nil;
    dispatch_queue_t queue=dispatch_queue_create("app.nimbo.screen-audio",DISPATCH_QUEUE_SERIAL);
    ~Impl(){
        {std::lock_guard lock(state->mutex);state->closed=true;state->samples.clear();}
        if(stream){
            auto done=std::make_shared<Completion>();
            [stream stopCaptureWithCompletionHandler:^(NSError*){dispatch_semaphore_signal(done->ready);}];
            dispatch_semaphore_wait(done->ready,dispatch_time(DISPATCH_TIME_NOW,2*NSEC_PER_SEC));
            [stream removeStreamOutput:sink type:SCStreamOutputTypeAudio error:nil];
        }
        // Flush callbacks before releasing the receiver; callbacks own only shared state.
        dispatch_sync(queue,^{});
        stream=nil;sink=nil;
    }
};

ScreenAudioCapture::ScreenAudioCapture(uint32_t process,bool includeProcess):impl_(std::make_unique<Impl>()){
    @autoreleasepool {
        if(!process)throw std::runtime_error("Missing audio target");
        struct ContentResult : Completion { SCShareableContent* content=nil; };
        auto result=std::make_shared<ContentResult>();
        [SCShareableContent getShareableContentExcludingDesktopWindows:YES onScreenWindowsOnly:NO
          completionHandler:^(SCShareableContent* content,NSError* error){
            result->content=content;result->ok=content && !error;dispatch_semaphore_signal(result->ready);
        }];
        wait(result);
        SCRunningApplication* target=nil;
        for(SCRunningApplication* app in result->content.applications)if(uint32_t(app.processID)==process){target=app;break;}
        if(includeProcess && !target)throw std::runtime_error("Application audio target unavailable");
        if(!result->content.displays.count)throw std::runtime_error("No display available");
        SCDisplay* display=result->content.displays.firstObject;
        SCContentFilter* filter=includeProcess?
            [[SCContentFilter alloc] initWithDisplay:display includingApplications:@[target] exceptingWindows:@[]]:
            [[SCContentFilter alloc] initWithDisplay:display excludingApplications:target?@[target]:@[] exceptingWindows:@[]];
        SCStreamConfiguration* config=[SCStreamConfiguration new];
        config.width=2;config.height=2;config.minimumFrameInterval=CMTimeMake(1,1);
        config.showsCursor=NO;config.capturesAudio=YES;config.sampleRate=48000;config.channelCount=2;
        config.excludesCurrentProcessAudio=YES;
        impl_->sink=[NimboScreenAudioSink new];impl_->sink->state=impl_->state;
        impl_->stream=[[SCStream alloc] initWithFilter:filter configuration:config delegate:impl_->sink];
        NSError* error=nil;
        if(![impl_->stream addStreamOutput:impl_->sink type:SCStreamOutputTypeAudio sampleHandlerQueue:impl_->queue error:&error])
            throw std::runtime_error("Cannot attach screen audio output");
        auto started=std::make_shared<Completion>();
        [impl_->stream startCaptureWithCompletionHandler:^(NSError* error){
            started->ok=error==nil;dispatch_semaphore_signal(started->ready);
        }];
        wait(started);
    }
}
ScreenAudioCapture::~ScreenAudioCapture()=default;
std::vector<int16_t> ScreenAudioCapture::read(){
    std::lock_guard lock(impl_->state->mutex);
    if(impl_->state->failed)throw std::runtime_error("Screen audio stream stopped");
    std::vector<int16_t> result;result.swap(impl_->state->samples);return result;
}
