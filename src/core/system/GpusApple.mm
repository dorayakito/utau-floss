// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/system/Gpus.hpp"

#import <Metal/Metal.h>

namespace utau::core {

std::vector<Gpu> listGpus() {
    std::vector<Gpu> gpus;
    @autoreleasepool {
        NSArray<id<MTLDevice>>* devices = MTLCopyAllDevices();
        for (id<MTLDevice> device in devices) gpus.push_back({std::string([device.name UTF8String]), -1});
        [devices release];
    }
    return gpus;
}

} // namespace utau::core
