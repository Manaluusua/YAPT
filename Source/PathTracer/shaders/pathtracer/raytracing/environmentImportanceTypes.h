#ifndef ENVIRONMENT_IMPORTANCE_TYPES_H
#define ENVIRONMENT_IMPORTANCE_TYPES_H

//shared with C++

#define ENVIRONMENT_IMPORTANCE_SIZE 1024
#define ENVIRONMENT_IMPORTANCE_MIPS 11
//a pass reads or calculates tiles of this size and reduces each of them to a texel
#define ENVIRONMENT_IMPORTANCE_TILE_SIZE 32
#define ENVIRONMENT_IMPORTANCE_TILE_MIPS 6
//the mip where the second pass begins
#define ENVIRONMENT_IMPORTANCE_COARSE_MIP 5

#endif
