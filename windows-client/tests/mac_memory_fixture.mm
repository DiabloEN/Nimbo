#import <AVFoundation/AVFoundation.h>
#include <unistd.h>

// Separate process: fixture encoding cannot warm the measured application's caches.
int main(int argc, char** argv)
{
    @autoreleasepool {
        if (argc != 2)
            return 2;

        NSURL* url = [NSURL fileURLWithPath:@(argv[1])];
        [[NSFileManager defaultManager] removeItemAtURL:url error:nil];
        NSError* error = nil;
        AVAssetWriter* writer = [[AVAssetWriter alloc] initWithURL:url
                                                       fileType:AVFileTypeMPEG4
                                                          error:&error];
        AVAssetWriterInput* input = [AVAssetWriterInput
            assetWriterInputWithMediaType:AVMediaTypeVideo
            outputSettings:@{
                AVVideoCodecKey: AVVideoCodecTypeH264,
                AVVideoWidthKey: @1280,
                AVVideoHeightKey: @720,
                AVVideoCompressionPropertiesKey: @{AVVideoAverageBitRateKey: @700000}
            }];
        AVAssetWriterInputPixelBufferAdaptor* adapter = [AVAssetWriterInputPixelBufferAdaptor
            assetWriterInputPixelBufferAdaptorWithAssetWriterInput:input
            sourcePixelBufferAttributes:@{
                (id)kCVPixelBufferPixelFormatTypeKey: @(kCVPixelFormatType_32ARGB),
                (id)kCVPixelBufferWidthKey: @1280,
                (id)kCVPixelBufferHeightKey: @720
            }];
        [writer addInput:input];
        if (![writer startWriting])
            return 3;
        [writer startSessionAtSourceTime:kCMTimeZero];

        for (int frame = 0; frame < 900; ++frame) {
            @autoreleasepool {
                while (!input.readyForMoreMediaData)
                    usleep(1000);
                CVPixelBufferRef pixel = nullptr;
                if (CVPixelBufferPoolCreatePixelBuffer(nullptr, adapter.pixelBufferPool, &pixel) != kCVReturnSuccess)
                    return 4;

                CVPixelBufferLockBaseAddress(pixel, 0);
                auto* bytes = (unsigned char*)CVPixelBufferGetBaseAddress(pixel);
                auto stride = CVPixelBufferGetBytesPerRow(pixel);
                for (int y = 0; y < 720; ++y) {
                    for (int x = 0; x < 1280; ++x) {
                        auto offset = y * stride + x * 4;
                        bytes[offset] = 255;
                        bytes[offset + 1] = (x / 8 + frame) % 256;
                        bytes[offset + 2] = y / 3;
                        bytes[offset + 3] = 160;
                    }
                }
                CVPixelBufferUnlockBaseAddress(pixel, 0);
                bool okay = [adapter appendPixelBuffer:pixel withPresentationTime:CMTimeMake(frame, 30)];
                CVPixelBufferRelease(pixel);
                if (!okay)
                    return 5;
            }
        }

        [input markAsFinished];
        dispatch_semaphore_t done = dispatch_semaphore_create(0);
        [writer finishWritingWithCompletionHandler:^{ dispatch_semaphore_signal(done); }];
        dispatch_semaphore_wait(done, DISPATCH_TIME_FOREVER);
        return writer.status == AVAssetWriterStatusCompleted ? 0 : 6;
    }
}
