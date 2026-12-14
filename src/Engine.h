#pragma once

#include <windows.h>

#include <d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <deque>
#include <vector>

#include "Camera.h"
#include "ConstantBuffers.h"
#include "FrameResource.h"
#include "Scene.h"
#include "Texture.h"

using Microsoft::WRL::ComPtr;

enum class SceneKind {
    SphereGrid,
    BoxTextured,
    NormalTangentMirrorTest,
    DamagedHelmet,
};

// 프로그램이 도는 동안 main()에서 하나만 만든다. 디바이스부터 펜스까지 GPU
// 객체를 갖고, 루트 시그니처와 PSO를 정하고, 한 프레임의 드로우를 기록한다.
class Engine {
  public:
    ~Engine();

    void Initialize(SceneKind sceneKind = SceneKind::SphereGrid);
    int Run();

  private:
    static constexpr UINT kWidth = 1920;
    static constexpr UINT kHeight = 1080;
    static constexpr UINT kBackBufferCount = 2;
    static constexpr UINT kHdrRtvSlot = kBackBufferCount * 2;
    // CPU가 GPU를 기다리지 않고 앞서 제출할 수 있는 프레임 수다. 스왑체인이
    // 정하는 kBackBufferCount와는 별개다.
    static constexpr UINT kFrameCount = 2;
    enum class TimedPass : UINT { Shadow, Sky, Mesh, ToneMap, Gui, Count };
    enum class Timestamp : UINT { Begin, End };
    static constexpr UINT kTimedPassCount = static_cast<UINT>(TimedPass::Count);
    static constexpr UINT kTimestampsPerPass = 2;
    static constexpr UINT kTimestampsPerFrame =
        kTimedPassCount * kTimestampsPerPass;
    // 256바이트 칸 1024개 중 하늘 b0과 패스 b1 두 벌에 3칸을 쓴다.
    // 나머지로 그림자와 메인에 모두 그리는 장면 항목 510개를 담을 수 있다.
    static constexpr UINT64 kConstantBufferSize = 256 * 1024;
    // 루트 시그니처의 파라미터 번호다. 0은 드로우별 b0(루트 CBV, VS와 PS),
    // 1은 PS의 공유 테이블 t0~t2, 2는 패스별 b1(루트 CBV, VS와 PS), 3은
    // 드로우별 재질 테이블 t3~t7, 4는 톤 매핑 입력 t8(HDR 장면)다.
    static constexpr UINT kRootMeshConstants = 0;
    static constexpr UINT kRootSharedTextures = 1;
    static constexpr UINT kRootPassConstants = 2;
    static constexpr UINT kRootMaterialTextures = 3;
    static constexpr UINT kRootHdrTexture = 4;
    static constexpr UINT kMaterialTableSize = 5;

    // 셰이더 가시 힙의 칸 배치다. 고정 공유 칸과 ImGui 폰트 칸을 앞에 두고,
    // 그 뒤부터 장면 재질, HDR 텍스처를 선형 할당한다.
    //   0: t0 irradiance   ┐
    //   1: t1 environment  │ 공유 테이블(루트 파라미터 1) = 0번부터 3칸
    //   2: t2 그림자 맵     ┘
    //   3: ImGui 폰트(엔진 테이블 밖, 백엔드가 직접 가리킴)
    //   4~: 재질 테이블마다 5칸씩 할당한 뒤 HDR 장면에 1칸을 쓴다.
    static constexpr UINT kIrradianceMapSlot = 0;
    static constexpr UINT kEnvironmentMapSlot = 1;
    static constexpr UINT kShadowMapSlot = 2;
    static constexpr UINT kSharedTableSize = 3;
    static constexpr UINT kGuiFontSlot = kSharedTableSize;
    static constexpr UINT kLinearSrvStart = kGuiFontSlot + 1;
    static constexpr UINT kSrvHeapSize = 256;

    // DSV 힙의 칸 배치다. 0은 메인 패스의 깊이 버퍼, 1은 그림자 맵이다.
    static constexpr UINT kMainDepthSlot = 0;
    static constexpr UINT kShadowDepthSlot = 1;
    static constexpr UINT kDsvHeapSize = 2;

    // 그림자 맵의 가로, 세로 해상도다(정사각형). 11/19 측정 실험에서 이 값을
    // 바꿔 가며 GPU 시간과 화질을 비교한다.
    static constexpr UINT kShadowMapSize = 2048;

    void CreateDevice();
    void CreateFrameResources();
    void CreateCommandObjects();
    void CreateGpuTimingQueries();
    void RecordTimestamp(TimedPass pass, Timestamp timestamp);
    void ReadGpuTimings(const FrameResource &frame);
    void CreateSwapChain();
    void CreateRenderTargets();
    void CreateHdrTarget();
    void CreateDepthBuffer();
    void CreateShadowMap();
    void CreatePipeline();
    void CreateFence();
    void LoadResources(SceneKind sceneKind);
    void CreateTextureViews();
    // 선형 할당 구역(kLinearSrvStart 이후)에서 SRV 힙 칸 하나를 돌려준다.
    UINT AllocateSrvSlot();
    D3D12_CPU_DESCRIPTOR_HANDLE SrvCpuHandle(UINT slot) const;
    D3D12_GPU_DESCRIPTOR_HANDLE SrvGpuHandle(UINT slot) const;
    D3D12_CPU_DESCRIPTOR_HANDLE RtvHandle(UINT slot) const;
    D3D12_CPU_DESCRIPTOR_HANDLE GuiRtvHandle(UINT backBufferIndex) const;
    // 그림자 맵에 DSV(그림자 패스가 깊이를 씀)와 SRV(메시 PS가 읽음)를 만든다.
    // 두 힙이 모두 만들어진 뒤 CreateTextureViews()가 부른다.
    void CreateShadowMapViews();
    void InitializeGui();
    void ShutdownGui();
    // ImGui 새 프레임을 시작하고 창을 만든 뒤 그릴 데이터를 확정한다. 커맨드
    // 리스트 기록은 Render() 끝에서 한다.
    void BuildGui();
    // 마우스(오른쪽 버튼을 누른 동안)와 키보드 입력으로 1인칭 카메라를
    // 움직인다. ImGui가 입력을 받은 뒤에 부른다.
    void UpdateCamera(float deltaSeconds);

    void Transition(ID3D12Resource *resource, D3D12_RESOURCE_STATES before,
                    D3D12_RESOURCE_STATES after);
    void Render();
    std::vector<UINT> CreateMaterialTables(const Scene &scene);
    // 그림자 패스는 재질 테이블을 생략한다. placement는 장면 전체에 적용한다.
    void DrawScene(FrameResource &frame, const Scene &scene,
                   const std::vector<UINT> *tables = nullptr,
                   const DirectX::XMMATRIX *placement = nullptr);
    void DrawMesh(FrameResource &frame, const Mesh &mesh,
                  const MeshConstants &constants);

    UINT64 Signal();
    void WaitForFenceValue(UINT64 value);
    void WaitForGpu();
    // resource를 GPU가 fenceValue를 지난 뒤에 놓도록 지연 해제 큐에 넣는다.
    void DeferRelease(ComPtr<ID3D12Resource> resource, UINT64 fenceValue);
    // 펜스가 지나간 항목을 큐에서 꺼내 놓는다. 프레임마다 부른다.
    void ReleaseCompletedResources();

    HWND m_window = nullptr;

    ComPtr<IDXGIFactory6> m_factory;
    ComPtr<ID3D12Device> m_device;
    ComPtr<ID3D12CommandQueue> m_commandQueue;
    ComPtr<ID3D12GraphicsCommandList> m_commandList;
    FrameResource m_frames[kFrameCount];
    UINT m_frameIndex = 0;
    ComPtr<ID3D12QueryHeap> m_timestampHeap;
    UINT64 m_timestampFrequency = 0;
    std::array<double, kTimedPassCount> m_gpuPassMs;

    ComPtr<IDXGISwapChain3> m_swapChain;
    ComPtr<ID3D12DescriptorHeap> m_rtvHeap;
    ComPtr<ID3D12Resource> m_renderTargets[kBackBufferCount];
    UINT m_rtvDescriptorSize = 0;
    UINT m_backBufferIndex = 0;

    // 같은 큐에서 프레임별로 쓰고 읽으므로 HDR 색 텍스처 한 장을 공유한다.
    ComPtr<ID3D12Resource> m_hdrTarget;
    UINT m_hdrSrvSlot = 0;

    // GPU만 읽고 쓰고 프레임들은 큐에서 차례로 실행되므로, 프레임이 2개 진행
    // 중이어도 하나면 된다.
    ComPtr<ID3D12DescriptorHeap> m_dsvHeap;
    UINT m_dsvDescriptorSize = 0;
    ComPtr<ID3D12Resource> m_depthBuffer;

    // 스포트라이트 시점의 깊이를 담는 텍스처다. 그림자 패스가 DSV로 깊이를
    // 쓰고, 같은 프레임의 메인 패스에서 메시 PS가 SRV(t2)로 읽는다. 메인 깊이
    // 버퍼와 같은 이유(GPU만 읽고 쓰고, 프레임들은 한 큐에서 차례로 실행된다)로
    // 프레임이 2개 진행 중이어도 하나면 된다.
    // 상태 흐름: 만들 때 DEPTH_WRITE → 그림자 패스 뒤 PIXEL_SHADER_RESOURCE →
    // 프레임 끝(Close 전)에 다시 DEPTH_WRITE. 프레임 경계에서는 늘
    // DEPTH_WRITE다.
    ComPtr<ID3D12Resource> m_shadowMap;

    ComPtr<ID3D12RootSignature> m_rootSignature;
    // 패스별 PSO다. 그림자 패스는 광원 시점의 깊이만, 하늘은 깊이 없이 안쪽
    // 면을, 메시는 깊이 테스트를 하며 바깥 면을 그린다.
    ComPtr<ID3D12PipelineState> m_shadowPipeline;
    ComPtr<ID3D12PipelineState> m_skyPipeline;
    ComPtr<ID3D12PipelineState> m_meshPipeline;
    ComPtr<ID3D12PipelineState> m_toneMapPipeline;

    Scene m_scene;
    Scene m_flashlight;
    bool m_showFlashlight = true;
    Mesh m_skyMesh;

    // t1(하늘), t0(하늘의 확산 조명), 기본 1×1 흰색 텍스처다. t0은 직접광 PBR로
    // 바꾸며 읽는 셰이더가 없어졌고, IBL 단계에서 다시 쓴다.
    Texture m_environmentMap;
    Texture m_irradianceMap;
    Texture m_defaultWhiteTexture;
    // 위 텍스처, 장면 재질 텍스처, ImGui 폰트의 SRV를 담는 셰이더 가시 힙이다.
    // 초기화 때 한 번 쓰고 다시 쓰지 않으므로 프레임마다 나누지 않는다.
    ComPtr<ID3D12DescriptorHeap> m_srvHeap;
    UINT m_srvDescriptorSize = 0;
    UINT m_nextSrvSlot = kLinearSrvStart;
    std::vector<UINT> m_itemTableStarts;
    std::vector<UINT> m_flashlightTableStarts;
    // ImGui 백엔드를 초기화했으면 소멸자에서 정리한다.
    bool m_guiInitialized = false;
    // ImGui가 kGuiFontSlot 칸에 SRV를 쓰고 아직 돌려주지 않았는지다.
    bool m_guiFontSlotUsed = false;

    // ImGui로 고치는 조명 설정이다. 메인 패스 b1과 그림자 패스의 광원 행렬을
    // 만들 때 쓴다.
    struct LightingSettings {
        // 스포트라이트는 격자 왼쪽 앞 위에서 격자 가운데를 비스듬히 겨눈다.
        // 그림자가 오른쪽 뒤로 떨어져, 앞줄 구의 그림자가 바닥과 뒷줄 구에
        // 함께 진다. 방향은 target - position을 정규화해서 구한다.
        // 격자는 x -2.4~2.4, z 3.6~5.9, 높이 0~0.8 범위다.
        DirectX::XMFLOAT3 position = {-2.0f, 4.0f, 2.5f};
        DirectX::XMFLOAT3 target = {0.0f, 0.4f, 4.75f};
        DirectX::XMFLOAT3 color = {1.0f, 1.0f, 1.0f};
        // BRDF에 1/π를 남기므로 세기 π는 빛을 정면으로 받는 흰 Lambert 면이
        // 거의 albedo 그대로(화면 값 1 근처) 보이는 값이다. 톤 매핑이 없어 1
        // 위는 잘리므로 이것을 기준 밝기로 둔다.
        float intensity = DirectX::XM_PI;
        // 격자 가장자리 구까지 빛이 닿도록 원뿔을 넓게 둔다.
        float spotPower = 4.0f;
        float fallOffStart = 0.0f;
        float fallOffEnd = 20.0f;
        int debugView = 0;
        bool forceMipZero = false;
    };
    LightingSettings m_lighting;

    // 구 격자 앞에서 두 줄 사이 (0, 0.4, 4.75)를 내려다본다. 높이 차 1.6,
    // 수평 거리 3.75다.
    Camera m_camera{{0.0f, 2.0f, 1.0f}, 0.0f, std::atan2(1.6f, 3.75f)};
    // 오른쪽 버튼을 누르고 있는 동안 커서를 숨기고 이 위치에 붙잡아 둔다.
    // 프레임마다 여기서 움직인 양만큼 돈다.
    bool m_mouseLook = false;
    POINT m_mouseLookAnchor = {};
    std::chrono::steady_clock::time_point m_lastFrameTime;

    ComPtr<ID3D12Fence> m_fence;
    // 마지막으로 Signal()에 넘긴 값이다. 각 프레임은 자기 값을
    // FrameResource::fenceValue에 따로 보관한다.
    UINT64 m_fenceCounter = 0;
    HANDLE m_fenceEvent = nullptr;

    // GPU가 아직 읽을 수 있어서 바로 놓지 못한 리소스와, 그 사용 뒤에 Signal한
    // 펜스 값이다. 커맨드 리스트와 디스크립터는 리소스 참조를 잡지 않으므로
    // 리소스를 놓는 시점을 펜스로 정한다. 지금은 업로드 버퍼만 들어온다.
    struct PendingRelease {
        UINT64 fenceValue = 0;
        ComPtr<ID3D12Resource> resource;
    };
    std::deque<PendingRelease> m_pendingReleases;
};
