#include "Platform.h"
#include <juce_gui_basics/juce_gui_basics.h>
#if JUCE_WINDOWS
 #define NOMINMAX
 #define WIN32_LEAN_AND_MEAN
 #include <windows.h>
 #include <psapi.h>
#elif JUCE_MAC
 #include <mach/mach.h>
#else
 #include <cstdio>
 #include <unistd.h>
#endif

namespace son::platform
{
std::size_t memoryUsed()
{
   #if JUCE_WINDOWS
    PROCESS_MEMORY_COUNTERS counters {};
    return GetProcessMemoryInfo (GetCurrentProcess(), &counters, sizeof counters) ? counters.WorkingSetSize : 0;
   #elif JUCE_MAC
    mach_task_basic_info info {};
    mach_msg_type_number_t count = MACH_TASK_BASIC_INFO_COUNT;
    return task_info (mach_task_self(), MACH_TASK_BASIC_INFO, reinterpret_cast<task_info_t> (&info), &count) == KERN_SUCCESS ? info.resident_size : 0;
   #else
    long pages = 0, resident = 0;
    if (auto* f = std::fopen ("/proc/self/statm", "r")) { if (std::fscanf (f, "%ld %ld", &pages, &resident) != 2) resident = 0; std::fclose (f); }
    return static_cast<std::size_t> (resident * sysconf (_SC_PAGESIZE));
   #endif
}

void keepInFrontOf (juce::Component& window, juce::Component& main)
{
   #if JUCE_WINDOWS
    if (auto* top = main.getTopLevelComponent(); top->getPeer() != nullptr && window.getPeer() != nullptr)
        SetWindowLongPtrW (static_cast<HWND> (window.getWindowHandle()), GWLP_HWNDPARENT, reinterpret_cast<LONG_PTR> (top->getWindowHandle()));
   #else
    juce::ignoreUnused (main);
    window.setAlwaysOnTop (true);
   #endif
}

int keyCodeAt (int row, int column)
{
   #if JUCE_WINDOWS
    constexpr UINT firstScanCode[] { 0x2c, 0x1e, 0x10, 0x02 };   // Z, A, Q and 1 on a US keyboard
    return static_cast<int> (MapVirtualKeyW (firstScanCode[row] + static_cast<UINT> (column), MAPVK_VSC_TO_VK));
   #else
    static const char* rows[] { "ZXCVBNM", "ASDFGHJKL", "QWERTYUIOP", "1234567890" };
    return column < static_cast<int> (std::strlen (rows[row])) ? rows[row][column] : 0;
   #endif
}

bool isPhysicalKeyDown (int row, int column)
{
    const int code = keyCodeAt (row, column);
    return code != 0 && juce::KeyPress::isKeyCurrentlyDown (code);
}
} // namespace son::platform
