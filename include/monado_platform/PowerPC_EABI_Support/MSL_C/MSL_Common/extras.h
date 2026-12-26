#ifndef _EXTRAS_H
#define _EXTRAS_H

#include <types.h>

#if defined(_WIN32)
#include <string.h>
#ifndef stricmp
#define stricmp _stricmp
#endif
#else
#include <strings.h>
#ifndef stricmp
#define stricmp strcasecmp
#endif
#endif

#endif
