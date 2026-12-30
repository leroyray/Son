// Not a plugin at all: it crashes, or never answers, as soon as a host looks inside.
#if defined(_WIN32)
 #include <windows.h>
 #define SHOWN extern "C" __declspec (dllexport)
 static void pauseABit() { Sleep (100); }
#else
 #include <unistd.h>
 #define SHOWN extern "C" __attribute__ ((visibility ("default")))
 static void pauseABit() { usleep (100000); }
#endif

SHOWN void* GetPluginFactory()
{
#if SON_HANG
    for (;;) pauseABit();
#else
    pauseABit();
    volatile int* nowhere = nullptr;
    *nowhere = 1;
    return nullptr;
#endif
}
