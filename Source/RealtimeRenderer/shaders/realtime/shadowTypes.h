#ifndef SHADOW_TYPES_H
#define SHADOW_TYPES_H

//shared by C++ and HLSL, see ShadowViewManager, ShadowRequestStage, ShadowAtlasStage and realtime/shadowCommon.hlsl
//
//every shadow casting light projects through one or more shadow views (a spot light 1, a point light 6 cube faces, a
//directional light one per clipmap level). A view's square is split into tilesPerAxis^2 tiles, each with a slot in one tile
//table shared by all views. A tile is rendered at a resolution level L: 2^L x 2^L pages of SHADOW_PAGE_SIZE^2 texels, each
//page backed by a physical page of the pool once something visible lands in it

#define SHADOW_PAGE_SIZE 128
#define SHADOW_MAX_TILE_LEVEL 3
#define SHADOW_MAX_PAGES_PER_TILE_SIDE (1 << SHADOW_MAX_TILE_LEVEL)
#define SHADOW_MAX_PAGES_PER_TILE (SHADOW_MAX_PAGES_PER_TILE_SIDE * SHADOW_MAX_PAGES_PER_TILE_SIDE)
#define SHADOW_MAX_TILES 32768
#define SHADOW_MAX_VIEWS 4096

//orthographic clipmap level of a directional light: tiles are world aligned squares in light space, addressed toroidally
#define SHADOW_VIEW_TYPE_DIRECTIONAL 0
//perspective view of a spot light or a point light cube face: the view's square is split into the tiles
#define SHADOW_VIEW_TYPE_PERSPECTIVE 1

//A light that changes is rendered from its new pose into a second set of tiles while the previous pose is still sampled, see
//ShadowPoseStage. The light's block of view slots has the views of pose 0, then the ones of pose 1. Pose state, at the index of the
//block's first view: uint layout (ShadowViewGPU::layout it belongs to), uint pose that is sampled, uint 1 while the other pose is
//being rendered, uint frame since when
#define SHADOW_POSE_STATE_SIZE_IN_BYTES 16
//a pose that takes longer is sampled even though pages are missing
#define SHADOW_POSE_MAX_BUILD_FRAMES 120

//tile request, per tile and frame: uint requested level + 1 (0: not requested), uint2 one bit per page touched at the tile's
//effective level (the requested one, or the finer level the tile is already backed at: bit page.y * 2^L + page.x), uint key and
//uint serial of what the tile shows (all receivers of a tile agree), uint distance of the nearest receiver (float bits), 2 uints padding
#define SHADOW_TILE_REQUEST_SIZE_IN_BYTES 32
#define SHADOW_TILE_REQUEST_LEVEL_OFFSET 0
#define SHADOW_TILE_REQUEST_BITS_OFFSET 4
#define SHADOW_TILE_REQUEST_KEY_OFFSET 12
#define SHADOW_TILE_REQUEST_SERIAL_OFFSET 16
#define SHADOW_TILE_REQUEST_DISTANCE_OFFSET 20

//persistent tile header: uint key, uint serial, uint active level + 1 (0: no backing), uint pending level + 1 (0: none), uint frame
//it was last requested in, uint frame since when dirty pages wait (0: none), uint frame since when the pending level is built
//(0: none), uint frame since when the pose the tile belongs to is being rendered (0: it is not, see ShadowPoseStage), then the mapped pages that no longer show the casters as they are: uint2 bits of the active table, uint2 of
//the pending one, then uint distance of the nearest receiver when it was last requested (float bits), 3 uints padding. The active
//level is what sampling uses, a tile asking for a finer level builds it as pending and swaps once every page it needs is rendered.
//Serial 0 gives the backing back
#define SHADOW_TILE_HEADER_SIZE_IN_BYTES 64
#define SHADOW_TILE_HEADER_KEY_OFFSET 0
#define SHADOW_TILE_HEADER_SERIAL_OFFSET 4
#define SHADOW_TILE_HEADER_ACTIVE_OFFSET 8
#define SHADOW_TILE_HEADER_PENDING_OFFSET 12
#define SHADOW_TILE_HEADER_LAST_REQUESTED_OFFSET 16
#define SHADOW_TILE_HEADER_DIRTY_SINCE_OFFSET 20
#define SHADOW_TILE_HEADER_POSE_SINCE_OFFSET 28
#define SHADOW_TILE_HEADER_DIRTY_OFFSET 32
#define SHADOW_TILE_HEADER_DISTANCE_OFFSET 48

//persistent page tables: per tile an active and a pending table of SHADOW_MAX_PAGES_PER_TILE uints (page y * 2^L + x)
#define SHADOW_PAGE_TABLE_ACTIVE 0
#define SHADOW_PAGE_TABLE_PENDING 1
#define SHADOW_PAGE_TABLE_SIZE_IN_BYTES (SHADOW_MAX_PAGES_PER_TILE * 4)
#define SHADOW_TILE_PAGE_TABLES_SIZE_IN_BYTES (2 * SHADOW_PAGE_TABLE_SIZE_IN_BYTES)
#define SHADOW_PAGE_ENTRY_MAPPED 0x80000000u
#define SHADOW_PAGE_ENTRY_RENDERED 0x40000000u
#define SHADOW_PAGE_ENTRY_PHYSICAL_MASK 0xFFFFu

//the pool: slices of SHADOW_POOL_SLICE_PAGES_PER_AXIS^2 pages, physical page = slice * SHADOW_POOL_SLICE_PAGES + y * axis + x
#define SHADOW_POOL_SLICE_PAGES_PER_AXIS 32
#define SHADOW_POOL_SLICE_PAGES (SHADOW_POOL_SLICE_PAGES_PER_AXIS * SHADOW_POOL_SLICE_PAGES_PER_AXIS)
#define SHADOW_MAX_POOL_SLICES 8
#define SHADOW_MAX_POOL_PAGES (SHADOW_MAX_POOL_SLICES * SHADOW_POOL_SLICE_PAGES)

//physical page metadata: uint owner (SHADOW_PAGE_OWNER_FREE or tile | page in tile << 15 | table << 21), uint frame it was mapped in
#define SHADOW_PAGE_META_SIZE_IN_BYTES 8
#define SHADOW_PAGE_OWNER_FREE 0xFFFFFFFFu
#define SHADOW_PAGE_OWNER_TILE_MASK 0x7FFFu
#define SHADOW_PAGE_OWNER_PAGE_SHIFT 15
#define SHADOW_PAGE_OWNER_TABLE_SHIFT 21

//the pages a frame could render compete for Realtime.Shadows.PageUpdateBudget in the order of these buckets. The first half are new
//pages where there is nothing to sample yet, by distance of the tile's nearest receiver. The second half are dirty pages, the
//pages of finer levels and the pages of a light's new pose: its first bucket is for the ones that waited long, the others are by distance, and every
//SHADOW_PRIORITY_AGE_STEP frames of waiting move a page up one
#define SHADOW_PRIORITY_BUCKETS 32
#define SHADOW_PRIORITY_DISTANCE_BUCKETS (SHADOW_PRIORITY_BUCKETS / 2)
#define SHADOW_PRIORITY_AGE_STEP 4

//when not even the coarsest levels fit into the pool, the tiles with the nearest receivers get the pages: ranks by distance, an
//octave from SHADOW_RANK_NEAREST on has 2^SHADOW_RANK_BITS of them. What a tile holds does not count, so the result does not depend
//on which tile asked first
#define SHADOW_RANK_BITS 5
#define SHADOW_RANK_NEAREST 0.5f
#define SHADOW_RANKS 512

//allocation state, uints.
//Persistent: free page count, pressure (SHADOW_PRESSURE_*), bias subtracted from the requested levels (SHADOW_LEVEL_BIAS_ONE per
//level), first rank that gets no pages (0: all ranks get them).
//The frame's counters: pages requested, allocated, failed (no free page left), deferred (over the budget), tiles requested, pages
//released, mapped pages rendered again, dirty pages whose turn has not come (Realtime.Shadows.Stagger).
//The stats of the last finished frame (read back): free, requested, allocated, failed, tiles requested, released, mapped, pool
//pages, rendered again, deferred, waiting, level bias.
//Bucket sums: per bucket the new pages, then per bucket the pages to render again, then per rank the pages its tiles need, then a 0.
//PrefixSumUtility turns them into what comes before each, the last one into the total. Cursors: what the tiles took from each of
//the buckets so far
#define SHADOW_ALLOC_FREE_COUNT 0
#define SHADOW_ALLOC_PRESSURE 1
#define SHADOW_ALLOC_LEVEL_BIAS 2
#define SHADOW_ALLOC_RANK_LIMIT 3
#define SHADOW_ALLOC_REQUESTED 4
#define SHADOW_ALLOC_ALLOCATED 5
#define SHADOW_ALLOC_FAILED 6
#define SHADOW_ALLOC_DEFERRED 7
#define SHADOW_ALLOC_TILES_REQUESTED 8
#define SHADOW_ALLOC_RELEASED 9
#define SHADOW_ALLOC_REDRAWN 10
#define SHADOW_ALLOC_WAITING 11
#define SHADOW_ALLOC_STATS 12
#define SHADOW_ALLOC_STATS_COUNT 12
#define SHADOW_ALLOC_BUCKET_SUMS 24
#define SHADOW_ALLOC_RANK_SUMS (SHADOW_ALLOC_BUCKET_SUMS + 2 * SHADOW_PRIORITY_BUCKETS)
#define SHADOW_ALLOC_BUCKET_SUMS_COUNT (2 * SHADOW_PRIORITY_BUCKETS + SHADOW_RANKS + 1)
#define SHADOW_ALLOC_BUCKET_CURSORS (SHADOW_ALLOC_BUCKET_SUMS + SHADOW_ALLOC_BUCKET_SUMS_COUNT)
#define SHADOW_ALLOC_STATE_UINTS (SHADOW_ALLOC_BUCKET_CURSORS + 2 * SHADOW_PRIORITY_BUCKETS)

#define SHADOW_PRESSURE_NONE 0
#define SHADOW_PRESSURE_LOW 1 //few pages are left
#define SHADOW_PRESSURE_FAILED 2 //pages were missing last frame

#define SHADOW_LEVEL_BIAS_ONE 16
#define SHADOW_LEVEL_BIAS_MAX (SHADOW_MAX_TILE_LEVEL * SHADOW_LEVEL_BIAS_ONE)

//pages to render this frame: uint count, 3 uints padding, then uint2 per page (physical page, tile | page in tile << 15 | table << 21)
#define SHADOW_RENDER_LIST_HEADER_SIZE_IN_BYTES 16
#define SHADOW_RENDER_LIST_ENTRY_SIZE_IN_BYTES 8

//per tile and frame, from the classification to the allocation, page bits: uint2 new pages with nothing to sample there yet, uint2
//new pages of a finer level, uint4 mapped pages to render again (uint2 of the active table, uint2 of the pending one), then uint
//table the new pages go to | their bucket << 8 | the finer level's bucket << 16 | the pages to render again's bucket << 24, then, from
//the allocation, uint the new pages with nothing to sample there that it could not render, 2 uints padding
#define SHADOW_TILE_SCRATCH_SIZE_IN_BYTES 48
#define SHADOW_TILE_SCRATCH_MISSING_OFFSET 36

//a slice is a SHADOW_POOL_SLICE_SIZE^2 D32 texture, page p of a slice starts at texel (p % axis, p / axis) * SHADOW_PAGE_SIZE
#define SHADOW_POOL_SLICE_SIZE (SHADOW_POOL_SLICE_PAGES_PER_AXIS * SHADOW_PAGE_SIZE)

//per tile and frame, written by the allocation: the pages rendered this frame, uint2 bits of the active table, uint2 of the pending one
#define SHADOW_TILE_RENDER_MASK_SIZE_IN_BYTES 16

//per view and frame: the rect of grid tiles that render pages, uint4 min x, min y, max x, max y (min > max: none)
#define SHADOW_VIEW_RECT_SIZE_IN_BYTES 16

//caster chunks: uint chunks written, uint chunks needed (can exceed the capacity), 2 uints padding, then uint4 per chunk
//(instance, view, first meshlet in the meshlet buffer, meshlet count)
#define SHADOW_CASTER_CHUNK_HEADER_SIZE_IN_BYTES 16
#define SHADOW_CASTER_CHUNK_SIZE_IN_BYTES 16

//one draw per (meshlet, page), in regions by pool slice and depth bias kind (the view type): region slice * 2 + type, a region's
//draws start at region * the region capacity in the args and the record buffers
#define SHADOW_BIAS_KINDS 2
#define SHADOW_DRAW_REGIONS (SHADOW_MAX_POOL_SLICES * SHADOW_BIAS_KINDS)
//draw record: uint instance, uint view, uint physical page, uint grid tile x | grid tile y << 8 | level << 16 | page x << 20 | page y << 24
#define SHADOW_DRAW_RECORD_SIZE_IN_BYTES 16

//draw state: uint draws per region (each region's draw count, can exceed the capacity), then the page clear's DrawIndirectArguments
#define SHADOW_DRAW_STATE_CLEAR_ARGS_OFFSET (SHADOW_DRAW_REGIONS * 4)
#define SHADOW_DRAW_STATE_SIZE_IN_BYTES (SHADOW_DRAW_STATE_CLEAR_ARGS_OFFSET + 16)

//request marking runs SHADOW_MARK_GROUP_SIZE^2 pixels per group, per tile and per page passes SHADOW_TILE_GROUP_SIZE threads per group
#define SHADOW_MARK_GROUP_SIZE 8
#define SHADOW_TILE_GROUP_SIZE 64

#endif
