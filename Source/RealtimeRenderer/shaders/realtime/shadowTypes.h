#ifndef SHADOW_TYPES_H
#define SHADOW_TYPES_H

//shared by C++ and HLSL, see ShadowViewManager and realtime/shadowCommon.hlsl
//
//every shadow casting light projects through one or more shadow views (a spot light 1, a point light 6 cube faces, a
//directional light one per clipmap level). A view's square is split into tilesPerAxis^2 tiles, each with a slot in one tile
//table shared by all views. A tile is rendered at a resolution level L: 2^L x 2^L pages of SHADOW_PAGE_SIZE^2 texels

#define SHADOW_PAGE_SIZE 128
#define SHADOW_MAX_TILE_LEVEL 3
#define SHADOW_MAX_PAGES_PER_TILE_SIDE (1 << SHADOW_MAX_TILE_LEVEL)
#define SHADOW_MAX_TILES 16384

//orthographic clipmap level of a directional light: tiles are world aligned squares in light space, addressed toroidally
#define SHADOW_VIEW_TYPE_DIRECTIONAL 0
//perspective view of a spot light or a point light cube face: the view's square is split into the tiles
#define SHADOW_VIEW_TYPE_PERSPECTIVE 1

//per tile and frame: uint requested level + 1 (0: not requested), uint2 one bit per page touched at the requested level
//(bit page.y * 2^L + page.x), uint padding
#define SHADOW_TILE_REQUEST_SIZE_IN_BYTES 16

//request marking runs SHADOW_MARK_GROUP_SIZE^2 pixels per group, the clear one tile per thread
#define SHADOW_MARK_GROUP_SIZE 8
#define SHADOW_CLEAR_GROUP_SIZE 64

#endif
