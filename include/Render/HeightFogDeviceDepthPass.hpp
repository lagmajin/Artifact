#pragma once

#include "HeightFogDeviceDepthConstants.hpp"
#include "ArtifactHeightFogShader.hpp"

#include <Buffer.h>
#include <DeviceContext.h>
#include <PipelineState.h>
#include <RenderDevice.h>
#include <Shader.h>
#include <ShaderResourceBinding.h>
#include <ShaderResourceVariable.h>
#include <Texture.h>
#include <TextureView.h>
#include <DiligentCore/Common/interface/RefCntAutoPtr.hpp>
#include <utility>

namespace Artifact {

// Initialize once per device. The caller owns the render targets and unbinds
// the raster attachments before dispatching.
template <typename Constants>
class FogComputePass {
public:
    bool initialize(Diligent::IRenderDevice& device, const char* source,
                    const char* constantName, bool usesLightDepth = false)
    {
        using namespace Diligent;
        if (binding_)
            return true;
        ShaderCreateInfo info;
        info.Desc.Name = "Height fog device depth";
        info.Desc.ShaderType = SHADER_TYPE_COMPUTE;
        info.SourceLanguage = SHADER_SOURCE_LANGUAGE_HLSL;
        info.ShaderCompiler = SHADER_COMPILER_DXC;
        info.EntryPoint = "main";
        info.Source = source;
        RefCntAutoPtr<IShader> shader;
        device.CreateShader(info, &shader);
        if (!shader)
            return false;
        ComputePipelineStateCreateInfo pipelineInfo;
        pipelineInfo.PSODesc.Name = info.Desc.Name;
        pipelineInfo.PSODesc.PipelineType = PIPELINE_TYPE_COMPUTE;
        pipelineInfo.PSODesc.ResourceLayout.DefaultVariableType = SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC;
        pipelineInfo.pCS = shader;
        RefCntAutoPtr<IPipelineState> pipeline;
        device.CreateComputePipelineState(pipelineInfo, &pipeline);
        if (!pipeline)
            return false;
        RefCntAutoPtr<IShaderResourceBinding> binding;
        pipeline->CreateShaderResourceBinding(&binding, true);
        if (!binding)
            return false;
        BufferDesc desc;
        desc.Name = "Height fog constants";
        desc.Size = sizeof(Constants);
        desc.BindFlags = BIND_UNIFORM_BUFFER;
        RefCntAutoPtr<IBuffer> constants;
        device.CreateBuffer(desc, nullptr, &constants);
        if (!constants)
            return false;
        auto* color = binding->GetVariableByName(SHADER_TYPE_COMPUTE, "colorTexture");
        auto* depth = binding->GetVariableByName(SHADER_TYPE_COMPUTE, "depthTexture");
        auto* output = binding->GetVariableByName(SHADER_TYPE_COMPUTE, "outputTexture");
        auto* params = binding->GetVariableByName(SHADER_TYPE_COMPUTE, constantName);
        auto* lightDepth = usesLightDepth
            ? binding->GetVariableByName(SHADER_TYPE_COMPUTE, "lightDepthTexture") : nullptr;
        if (!color || !depth || !output || !params || (usesLightDepth && !lightDepth))
            return false;
        params->Set(constants);
        color_ = color;
        depth_ = depth;
        output_ = output;
        lightDepth_ = lightDepth;
        constants_ = std::move(constants);
        pipeline_ = std::move(pipeline);
        binding_ = std::move(binding);
        return true;
    }

    bool dispatch(Diligent::IDeviceContext& context,
                  Diligent::ITextureView& color, Diligent::ITextureView& depth,
                  Diligent::ITextureView& output, const Constants& params,
                  Diligent::ITextureView* lightDepth = nullptr)
    {
        using namespace Diligent;
        const auto matches = [&](ITextureView& view) {
            const auto& desc = view.GetTexture()->GetDesc();
            return view.GetDesc().MostDetailedMip == 0 && desc.SampleCount == 1 &&
                   desc.Width == params.w && desc.Height == params.h;
        };
        if (!binding_ || !params.w || !params.h ||
            output.GetTexture() == color.GetTexture() || output.GetTexture() == depth.GetTexture() ||
            !matches(color) || !matches(depth) || !matches(output) ||
            (lightDepth_ && (!lightDepth || lightDepth->GetTexture() == output.GetTexture())))
            return false;
        context.UpdateBuffer(constants_, 0, sizeof(params), &params,
                             RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
        color_->Set(&color);
        depth_->Set(&depth);
        output_->Set(&output);
        if (lightDepth_)
            lightDepth_->Set(lightDepth);
        context.SetPipelineState(pipeline_);
        context.CommitShaderResources(binding_, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
        DispatchComputeAttribs dispatch;
        dispatch.ThreadGroupCountX = (params.w + 7) / 8;
        dispatch.ThreadGroupCountY = (params.h + 7) / 8;
        dispatch.ThreadGroupCountZ = 1;
        context.DispatchCompute(dispatch);
        return true;
    }

private:
    Diligent::RefCntAutoPtr<Diligent::IPipelineState> pipeline_;
    Diligent::RefCntAutoPtr<Diligent::IShaderResourceBinding> binding_;
    Diligent::RefCntAutoPtr<Diligent::IBuffer> constants_;
    Diligent::IShaderResourceVariable* color_ = nullptr;
    Diligent::IShaderResourceVariable* depth_ = nullptr;
    Diligent::IShaderResourceVariable* output_ = nullptr;
    Diligent::IShaderResourceVariable* lightDepth_ = nullptr;
};

class HeightFogDeviceDepthPass : public FogComputePass<HeightFogDeviceDepthConstants> {
public:
    bool initialize(Diligent::IRenderDevice& device)
    {
        return FogComputePass::initialize(device, heightFogDeviceDepthShader,
                                          "HeightFogDeviceDepthConstants");
    }
};

} // namespace Artifact
