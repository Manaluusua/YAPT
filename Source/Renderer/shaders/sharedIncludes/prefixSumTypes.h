#ifndef PREFIX_SUM_TYPES_H
#define PREFIX_SUM_TYPES_H

//shared by C++ and HLSL, see PrefixSumUtility.h and common/prefixSum.comp

//one group scans a block of PREFIX_SUM_BLOCK_SIZE uints
#define PREFIX_SUM_GROUP_SIZE 256
#define PREFIX_SUM_VALUES_PER_THREAD 16
#define PREFIX_SUM_BLOCK_SIZE (PREFIX_SUM_GROUP_SIZE * PREFIX_SUM_VALUES_PER_THREAD)

#define PREFIX_SUM_FLAG_INCLUSIVE 0x1u
#define PREFIX_SUM_FLAG_GPU_COUNT 0x2u

#endif
