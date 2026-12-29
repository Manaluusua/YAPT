
#ifndef INCL_GLOBALDEFINITIONS_HLSL
#define INCL_GLOBALDEFINITIONS_HLSL

#ifdef DX12

#define SHADERTABLE_EXTRADATA_DECLARE(DataType) ConstantBuffer<DataType> ___ShaderTableExtraData___ : register(b0, space0)
#define SHADERTABLE_EXTRADATA (___ShaderTableExtraData___)

//the pipeline's push constants (Gfx::pushConstants), at most one block of MAX_PUSH_CONSTANT_SIZE_IN_BYTES (128).
//space9999 is PUSH_CONSTANT_REGISTER_SPACE (GfxTypes.h)
#define PUSH_CONSTANTS_DECLARE(DataType, name) ConstantBuffer<DataType> name : register(b0, space9999)

#elif VK

#define SHADERTABLE_EXTRADATA_DECLARE(DataType) [[vk::shader_record_ext]] ConstantBuffer<DataType> ___ShaderTableExtraData___ : register(b0, space0);
#define SHADERTABLE_EXTRADATA (___ShaderTableExtraData___)

#define PUSH_CONSTANTS_DECLARE(DataType, name) [[vk::push_constant]] ConstantBuffer<DataType> name

#endif

//values from a draw's arguments, as a member of a vertex shader's input struct. Needs shader model 6.8 ("shaderModel": "6_8"
//in the stage's definition) and on Vulkan the shaderDrawParameters feature (BaseVertex, BaseInstance)
struct DrawParameters
{
	uint vertexId : SV_VertexID;
	uint startVertex : SV_StartVertexLocation; //the draw's firstVertex
	uint startInstance : SV_StartInstanceLocation; //the draw's firstInstance
};

#ifdef DX12

//SV_VertexID starts from 0 in every draw
uint getDrawVertexIndex(DrawParameters draw) { return draw.startVertex + draw.vertexId; }

//platform clip space (RenderView::getViewProjectionPlatform) to texture uv, (0, 0) at the top left: y points up
float2 platformNdcToUV(float2 ndc) { return float2(ndc.x * 0.5f + 0.5f, 0.5f - ndc.y * 0.5f); }
float2 platformUVToNdc(float2 uv) { return float2(uv.x * 2.f - 1.f, 1.f - uv.y * 2.f); }
//for differences between positions
float2 platformNdcDeltaToUV(float2 delta) { return float2(delta.x * 0.5f, -delta.y * 0.5f); }

#elif VK

//SV_VertexID is VertexIndex, which already includes firstVertex
uint getDrawVertexIndex(DrawParameters draw) { return draw.vertexId; }

//platform clip space (RenderView::getViewProjectionPlatform) to texture uv, (0, 0) at the top left: y points down
float2 platformNdcToUV(float2 ndc) { return float2(ndc.x * 0.5f + 0.5f, ndc.y * 0.5f + 0.5f); }
float2 platformUVToNdc(float2 uv) { return uv * 2.f - 1.f; }
//for differences between positions
float2 platformNdcDeltaToUV(float2 delta) { return delta * 0.5f; }

#endif

uint getDrawStartInstance(DrawParameters draw) { return draw.startInstance; }

#endif
