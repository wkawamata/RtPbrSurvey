
#pragma once
#include "Renderer/ParticleRenderPass.h"
#include <array>
#include <functional>
#include <memory>
#include <vector>

namespace Engine
{
struct WideWaterSurface
{
    std::array<float, 2> center{};
    std::array<float, 2> halfSize{};
    float level = 0;
    float flowSpeed = 0;
    bool ellipse = false;
    struct Wave
    {
        std::array<float, 2> center{};
        float age = 0;
        float amplitude = 0;
    };
    std::array<Wave, 2> waves{};
    static constexpr float WaveSpeed = 2.5f;
    float time = 0;
    bool overlayPic = false;
    bool outletWave = false;
    std::array<float, 2> outletDirectionXZ{0.0f, 1.0f};
    // Each sample stores XZ, half width, and distance along the river.
    std::shared_ptr<const std::vector<std::array<float, 4>>> riverSamples;
};

class WaterSurfacePass
{
public:
    void Create(ID3D12Device* device, D3D12_SHADER_BYTECODE splatVs, D3D12_SHADER_BYTECODE splatPs,
                D3D12_SHADER_BYTECODE fullscreenVs, D3D12_SHADER_BYTECODE filterPs,
                D3D12_SHADER_BYTECODE compositePs, D3D12_SHADER_BYTECODE splashVs, D3D12_SHADER_BYTECODE splashPs,
                D3D12_SHADER_BYTECODE hybridPs);
    void SetRiverSamples(ID3D12Device* device, const std::vector<std::array<float, 4>>* samples);
    void SetEffects(bool foam, bool splash) { foam_ = foam; splashEnabled_ = splash; }
    bool Matches(ID3D12Resource* depth, ID3D12Resource* color, bool wide) const;
    void Resize(ID3D12Resource* depth, ID3D12Resource* color, bool wide);
    void Record(ID3D12GraphicsCommandList* commands, const ParticleDrawDesc& camera,
                const DirectX::XMFLOAT4X4& inverseViewProjection, const ParticleRenderPass& particles,
                float radius, const std::array<float, 3>& extent, const std::array<float, 3>& offset,
                const std::function<void(const char*)>& checkpoint, const WideWaterSurface* wide = nullptr,
                bool orthographic = false);
private:
    struct Constants
    {
        DirectX::XMFLOAT4X4 viewProjection;
        DirectX::XMFLOAT4X4 inverseViewProjection;
        DirectX::XMFLOAT3 cameraPosition;
        float radius;
        DirectX::XMFLOAT3 cameraRight;
        float width;
        DirectX::XMFLOAT3 cameraUp;
        float height;
        UINT filterAxis;
        DirectX::XMFLOAT3 boundsMinimum;
        DirectX::XMFLOAT3 boundsMaximum;
        float foamEnabled;
        UINT wideShape;
        float wideTime;
        float wideFlow;
        float wideLevel;
    };
    D3D12_CPU_DESCRIPTOR_HANDLE Rtv(UINT index) const;
    D3D12_GPU_DESCRIPTOR_HANDLE Srv(UINT index) const;
    void Texture(UINT index, DXGI_FORMAT format, bool renderTarget);
    ID3D12Device* device_ = nullptr;
    ID3D12Resource* depth_ = nullptr;
    ID3D12Resource* color_ = nullptr;
    UINT width_ = 0;
    UINT height_ = 0;
    Microsoft::WRL::ComPtr<ID3D12RootSignature> root_;
    Microsoft::WRL::ComPtr<ID3D12PipelineState> splat_, filter_, composite_, splash_, hybrid_;
    Microsoft::WRL::ComPtr<ID3D12Resource> riverSamples_;
    bool wideTargets_ = false;
    bool foam_ = true;
    bool splashEnabled_ = false;
    Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> srvHeap_, rtvHeap_;
    std::array<Microsoft::WRL::ComPtr<ID3D12Resource>, 5> textures_;
};
}
