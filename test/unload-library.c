// A library with writable data, which test-platform.c loads and unloads
// while another thread visits global roots.

#ifdef _WIN32
#define EXPORT __declspec(dllexport)
#else
#define EXPORT __attribute__((visibility("default")))
#endif

EXPORT int unload_data[65536] = {1};
