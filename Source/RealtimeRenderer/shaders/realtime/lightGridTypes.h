#ifndef LIGHT_GRID_TYPES_H
#define LIGHT_GRID_TYPES_H

//shared by C++ and HLSL, see RealtimeLightGridStage and realtime/lightGrid.hlsl

//a froxel covers LIGHT_GRID_TILE_SIZE^2 pixels and one of LIGHT_GRID_SLICES exponential slices from the near to the far plane
#define LIGHT_GRID_TILE_SIZE 64
#define LIGHT_GRID_SLICES 32
#define LIGHT_GRID_GROUP_SIZE 4

//per froxel one bit per slot of the light CullingStage's visible list, in words of LIGHT_GRID_BITS_PER_WORD
#define LIGHT_GRID_BITS_PER_WORD 32

#endif
