#import <Foundation/Foundation.h>

// Thermal pressure state via the public NSProcessInfo API: 0 nominal,
// 1 fair, 2 serious, 3 critical. Kept in this tiny Objective-C++ file so the
// rest of the core stays plain C++.
extern "C" int tmog_thermalState(void)
{
    @autoreleasepool {
        return (int)NSProcessInfo.processInfo.thermalState;
    }
}
