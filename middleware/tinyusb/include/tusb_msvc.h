#pragma once
#include <stdlib.h>
/* cl requires a literal. No D-cache in this host build; cover both the
 * stack's four-byte alignment and the native event pointer alignment. */
#define TU_ATTR_ALIGNED(n) __declspec(align(8))
#define TU_ATTR_SECTION(name)
#define TU_ATTR_PACKED
#define TU_ATTR_PACKED_BEGIN __pragma(pack(push, 1))
#define TU_ATTR_PACKED_END __pragma(pack(pop))
#define TU_ATTR_BIT_FIELD_ORDER_BEGIN
#define TU_ATTR_BIT_FIELD_ORDER_END
#define TU_ATTR_ALWAYS_INLINE
#define TU_ATTR_DEPRECATED(msg) __declspec(deprecated(msg))
#define TU_ATTR_UNUSED
#define TU_ATTR_USED
#define TU_ATTR_WEAK
#define TU_ATTR_FALLTHROUGH ((void)0)
#define TU_BYTE_ORDER TU_LITTLE_ENDIAN
#define TU_BITFIELD_ORDER TU_BITFIELD_LE
#define TU_BSWAP16(x) _byteswap_ushort(x)
#define TU_BSWAP32(x) _byteswap_ulong(x)
