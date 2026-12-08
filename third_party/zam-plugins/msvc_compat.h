#pragma once
// Tonematic: POSIX integer type names some ZAM plugins use, which MSVC lacks.
#if defined(_MSC_VER)
typedef unsigned int uint;
typedef unsigned long ulong;
#endif
