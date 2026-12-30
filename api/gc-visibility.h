#ifndef GC_VISIBILITY_H_
#define GC_VISIBILITY_H_

#ifdef _WIN32
// PE/COFF has no symbol visibility.
#define GC_INTERNAL
#define GC_PUBLIC
#else
#define GC_INTERNAL __attribute__((visibility("hidden")))
#define GC_PUBLIC __attribute__((visibility("default")))
#endif

// FIXME: Conflict with bdw-gc GC_API.  Switch prefix?
#ifndef GC_API_
#ifdef __cplusplus
#define GC_API_ extern "C" GC_INTERNAL
#else
#define GC_API_ GC_INTERNAL
#endif
#endif

#endif // GC_VISIBILITY_H
