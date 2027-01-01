#ifndef GI_TYPES_H
#define GI_TYPES_H

//shared by C++ and HLSL, see RealtimeGIData, RealtimeGIChanges, GIReferenceStage, WorldCacheStage, ScreenProbeStage and realtime/gi/giResources.hlsl

//Realtime.GI.Mode
#define GI_MODE_OFF 0
#define GI_MODE_REFERENCE 1
#define GI_MODE_CACHE 2
#define GI_MODE_PROBES 3

//the numbers of getSkyBoxColor
#define GI_ENVIRONMENT_NONE 0
#define GI_ENVIRONMENT_CUBE 1
#define GI_ENVIRONMENT_LONGLAT 2

//texels per side of the averaged environment (octahedral), and of the map it is made from
#define GI_ENVIRONMENT_SIZE 16
#define GI_ENVIRONMENT_FINE_SIZE 256

#define GI_GROUP_SIZE 8

#define GI_REFERENCE_MAX_PATHS 64 //per pixel and frame
#define GI_REFERENCE_MAX_HITS 16 //per path

//spheres in which light changes, see isLightChanging
#define GI_MAX_CHANGES 64
//an instance counts as moving for this many frames after its last pose
#define GI_MOVING_POSE_FRAMES 8

//from the light trees, a point compares them before it tests one with a ray
#define GI_LIGHT_CANDIDATES 4

//see isSampledEmitter
#define GI_EMITTER_LIMIT_REFERENCE 1.f
#define GI_EMITTER_LIMIT_CACHE 1.f
#define GI_EMITTER_LIMIT_PROBE 0.25f

//The world cache (realtime/gi/worldCache.hlsl): a table of cells, which are looked up in buckets
#define GI_CACHE_BUCKET_SIZE 16
#define GI_CACHE_BUCKET_COUNT 16384
#define GI_CACHE_CELL_COUNT (GI_CACHE_BUCKET_COUNT * GI_CACHE_BUCKET_SIZE)
#define GI_CACHE_CELL_SIZE_IN_BYTES 64
#define GI_NO_CELL 0xFFFFFFFFu
//cells closer than this many near planes are as large as cells at that distance
#define GI_CACHE_MIN_DISTANCE 10.f

//who asks for a cell
#define GI_CACHE_REQUEST_BY_CELL 0 //the ray of another cell
#define GI_CACHE_REQUEST_BY_PIXEL 1 //a pixel, or a ray that starts at a visible surface

#define GI_CACHE_RAYS_PER_UPDATE 4
#define GI_CACHE_MAX_ALBEDO 0.95f //more would let light bounce forever
//updates that the average of a cell keeps while something changes. Afterwards it keeps a share of all updates since then. With a larger share
//there is less noise, but light that is gone fades slower, because the cells give it to each other
#define GI_CACHE_KEPT_UPDATES 4
#define GI_CACHE_KEPT_SHARE_DIVISOR 8
#define GI_CACHE_KEPT_UPDATES_AROUND_MOVING 2 //where many rays hit something that moves

//frames without a request until a cell is removed, the short time is for a bucket that is nearly full, and for a table that is half full
#define GI_CACHE_RETENTION_FRAMES 120
#define GI_CACHE_SHORT_RETENTION_FRAMES 30
#define GI_CACHE_MIN_FREE_IN_BUCKET 4
#define GI_CACHE_FREE_PASSES 8 //frames until all cells were checked

//list of the requests of a frame: uint count, 3 uints padding, then a uint per request: the cell, from giRequestCells on with its priority and
//who asked for it. The list of granted requests has the same entries without the count
#define GI_CACHE_LIST_HEADER_SIZE_IN_BYTES 16
#define GI_CACHE_LIST_CELL_MASK 0xFFFFFFu
#define GI_CACHE_LIST_PRIORITY_SHIFT 24
#define GI_CACHE_LIST_PRIORITY_MASK 0x1Fu
#define GI_CACHE_LIST_BY_PIXEL 0x80000000u

//priorities, see priorityBuckets.hlsl: cells without light that a pixel asked for, other cells without light and those with very old
//light, then the rest by the time since their last update
#define GI_CACHE_PRIORITIES 32
#define GI_CACHE_OLD_LIGHT_IN_FRAMES 64

//state, uints: cells in use, then the counters of the frame, then per priority the requests and how many of them were handled, then the counters
//of the last frames, which are read back
#define GI_CACHE_STATE_USED 0
#define GI_CACHE_STATE_REQUESTED 1
#define GI_CACHE_STATE_GRANTED 2
#define GI_CACHE_STATE_UPDATED 3
#define GI_CACHE_STATE_CREATED 4
#define GI_CACHE_STATE_FREED 5
#define GI_CACHE_STATE_NO_ROOM 6 //requests that found a full bucket
#define GI_CACHE_STATE_DUPLICATES 7 //cells that exist twice, which must never happen
#define GI_CACHE_STATE_OLDEST_LIGHT 8 //most frames since the last update of a requested cell
#define GI_CACHE_STATE_UPDATED_PROBES 9 //written by giTraceProbes, only for the log
#define GI_CACHE_STATE_NEW_PROBES 10
#define GI_CACHE_STATE_PROBE_REQUESTS 11
#define GI_CACHE_STATE_COUNTERS 12
#define GI_CACHE_STATE_BUCKET_SUMS GI_CACHE_STATE_COUNTERS
#define GI_CACHE_STATE_BUCKET_SUMS_COUNT (GI_CACHE_PRIORITIES + 1)
#define GI_CACHE_STATE_BUCKET_CURSORS (GI_CACHE_STATE_BUCKET_SUMS + GI_CACHE_STATE_BUCKET_SUMS_COUNT)
#define GI_CACHE_STATE_STATS (GI_CACHE_STATE_BUCKET_CURSORS + GI_CACHE_PRIORITIES)
#define GI_CACHE_STATS_FRAMES 64
#define GI_CACHE_STATS_FRAME_UINTS (1 + GI_CACHE_STATE_COUNTERS) //frame, then the counters
#define GI_CACHE_STATE_UINTS (GI_CACHE_STATE_STATS + GI_CACHE_STATS_FRAMES * GI_CACHE_STATS_FRAME_UINTS)

#define GI_CACHE_GROUP_SIZE 64

//Screen probes (realtime/gi/screenProbes.hlsl): the screen is divided into tiles, and each one has a probe or borrows one
//rays of an update, one through each field of a grid over the hemisphere
#define GI_PROBE_RAY_GRID_SIZE 8
#define GI_PROBE_RAYS (GI_PROBE_RAY_GRID_SIZE * GI_PROBE_RAY_GRID_SIZE)
#define GI_PROBE_EMITTER_SAMPLES 4
//what the resolve needs to know about an update: a record per ray, then one per sampled emitter
#define GI_PROBE_RECORDS (GI_PROBE_RAYS + GI_PROBE_EMITTER_SAMPLES)
#define GI_PROBE_RECORD_SIZE_IN_BYTES 16
#define GI_PROBE_SIZE_IN_BYTES 32
#define GI_PROBE_COEFFICIENTS 27 //three bands of spherical harmonics, RGB
#define GI_PROBE_LIGHT_SIZE_IN_BYTES 124
#define GI_PROBE_PIXEL_LIGHT_SIZE_IN_BYTES 56
//in place of the number of updates
#define GI_PROBE_SKY 0xFFFFFFFFu
#define GI_PROBE_BORROWED 0xFFFFFFFEu

#define GI_PROBE_REPROJECT_GROUP_TILES 2 //per side, that a group of probeReproject.comp works on

//How many updates a probe can have while something changes, so that its average follows with a weight of 1/16, and on a surface that moves with 1/4.
//See NEW_UPDATE_WEIGHT in probeResolve.comp
#define GI_PROBE_KEPT_UPDATES 61
#define GI_PROBE_KEPT_UPDATES_MOVING 13
//where many rays hit something that moves, with a weight of 1/2
#define GI_PROBE_KEPT_UPDATES_AROUND_MOVING 5

//Every tile can ask for an update. A new probe is only asked for at the coarsest level of its area that is not complete: the area, then its quarters,
//and so on down to its tiles
#define GI_PROBE_MAX_AREA_TILES 8 //per side
//priorities, see priorityBuckets.hlsl: the three for new probes, then probes with few updates, then all others by the time since their last update.
//The ones that wait too long move ahead, up to GI_PROBE_PRIORITY_FINER_LEVELS
#define GI_PROBE_PRIORITIES 32
#define GI_PROBE_PRIORITY_AREA 0
#define GI_PROBE_PRIORITY_SECOND_LEVEL 1
#define GI_PROBE_PRIORITY_FINER_LEVELS 2
#define GI_PROBE_PRIORITY_FEW_UPDATES 3
#define GI_PROBE_FEW_UPDATES 4
#define GI_PROBE_FRAMES_PER_PRIORITY 8 //of probes with few updates
#define GI_PROBE_MIN_UPDATE_BUDGET 64

//uint per tile: priority of its request, or GI_PROBE_NO_REQUEST. After the grant, GIConstants::frame << GI_PROBE_REQUEST_FRAME_SHIFT is added if
//the tile gets its update in this frame
#define GI_PROBE_NO_REQUEST 0xFF
#define GI_PROBE_REQUEST_FRAME_SHIFT 8

//probes that are updated in a frame, uints: how many, how many of them are new, how many requests there were, and the rounds (float, the average
//number of updates per probe) since the last change. Then the requests per priority, the place of the next one in the list, and the list of tiles
#define GI_PROBE_UPDATES_COUNT 0
#define GI_PROBE_UPDATES_NEW 1
#define GI_PROBE_UPDATES_REQUESTED 2
#define GI_PROBE_UPDATES_ROUNDS 3
#define GI_PROBE_UPDATES_PRIORITY_COUNTS 4
#define GI_PROBE_UPDATES_PRIORITY_PLACES (GI_PROBE_UPDATES_PRIORITY_COUNTS + GI_PROBE_PRIORITIES)
#define GI_PROBE_UPDATES_HEADER (GI_PROBE_UPDATES_PRIORITY_PLACES + GI_PROBE_PRIORITIES)
//arguments: a group per probe in rows of GI_PROBE_GROUPS_PER_ROW, then a thread per probe in groups of GI_PROBE_LIST_GROUP_SIZE
#define GI_PROBE_GROUPS_PER_ROW 32768
#define GI_PROBE_ARGUMENTS_PER_THREAD_IN_BYTES 12
#define GI_PROBE_ARGUMENTS_SIZE_IN_BYTES 24

//lists of the probes for blocks of 1x1, 2x2, 4x4 and 8x8 tiles, up to the size of an area. In place of a probe's index:
#define GI_PROBE_LEVELS 4
#define GI_NO_PROBE 0xFFFFFFFFu
#define GI_NO_PROBE_ONLY_SKY 0xFFFFFFFEu
#define GI_PROBE_LIST_GROUP_SIZE 64

//giPixels: frames that the average of a pixel keeps while something changes, so that its light follows with a weight of 1/8, afterwards a share of all
//frames since then. See NEW_FRAME_WEIGHT in giPixels.comp
#define GI_PIXEL_KEPT_FRAMES 22
#define GI_PIXEL_KEPT_SHARE_DIVISOR 2

#endif
