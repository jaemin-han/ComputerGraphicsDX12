// 위에서 아래로 읽는다. Initialize()는 객체를 만드는 순서를, Render()는 한
// 프레임 동안 GPU에 시키는 일 전체를 보여 준다. 프레임 2개를 동시에 진행해
// GPU가 이전 프레임을 실행하는 동안 CPU가 다음 프레임을 기록한다.

#include "Engine.h"

#include <d3d12sdklayers.h>

#include <algorithm>
#include <array>
#include <cassert>
#include <map>
#include <climits>
#include <cmath>
#include <cstddef>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <string>

#include <imgui.h>
#include <imgui_impl_dx12.h>
#include <imgui_impl_win32.h>

#include "Geometry.h"
#include "GltfLoader.h"
#include "Pipeline.h"
#include "Util.h"
#include "Window.h"

using namespace DirectX;

namespace {

constexpr DXGI_FORMAT kBackBufferFormat = DXGI_FORMAT_R8G8B8A8_UNORM;
// 톤 매핑의 선형 출력은 _SRGB RTV가 인코딩하고 ImGui는 _UNORM RTV에 그린다.
constexpr DXGI_FORMAT kSceneRenderTargetFormat =
    DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
constexpr DXGI_FORMAT kHdrTargetFormat = DXGI_FORMAT_R16G16B16A16_FLOAT;
constexpr D3D12_CLEAR_VALUE kHdrClearValue = {
    kHdrTargetFormat, {0.0f, 0.2f, 0.4f, 1.0f}};
// 스텐실은 아직 쓰지 않는다.
constexpr DXGI_FORMAT kDepthFormat = DXGI_FORMAT_D32_FLOAT;

#ifdef _DEBUG
constexpr bool kEnableDebugLayer = true;
#else
constexpr bool kEnableDebugLayer = false;
#endif
// GPU 기반 검증이다. 기본 디버그 레이어는 디스크립터 테이블로 읽는 자원의
// 상태(배리어)를 검사하지 못한다. 셰이더가 실제로 읽는 순간을 GPU에서 검사하는
// 이 기능을 켜야 잡힌다. 매우 느려서 기본으로는 끄고, 배리어를 바꿨을 때만
// 잠시 true로 바꿔 Debug 빌드로 확인한다.
constexpr bool kEnableGpuBasedValidation = false;

// DirectXMath는 행 우선이고 HLSL cbuffer는 기본이 열 우선이라 전치해서 넣는다.
// 법선 행렬(역행렬의 전치)을 전치하면 역행렬이 되므로 invTranspose에는
// 역행렬을 그대로 넣는다.
MeshConstants MakeMeshConstants(FXMMATRIX model,
                                const Material &material = {}) {
    MeshConstants constants = {};
    XMStoreFloat4x4(&constants.model, XMMatrixTranspose(model));
    XMVECTOR determinant;
    XMStoreFloat4x4(&constants.invTranspose,
                    XMMatrixInverse(&determinant, model));
    constants.modelHandedness = XMVectorGetX(determinant) < 0.0f ? -1.0f : 1.0f;
    constants.material = material;
    return constants;
}

// 스포트라이트 시점의 뷰 행렬과 투영 행렬을 만든다. 그림자 맵은 "광원이
// 카메라라면 보일 장면의 깊이"라서, 메인 카메라의 Camera::View()와 projection이
// 하는 일을 광원에 대해 한다(13.4 [읽기 1]). position은 광원의 월드 위치,
// direction은 비추는 쪽으로 가는 단위 벡터다. DirectXMath 행 우선 행렬 그대로
// 돌려주고, Render()가 b1에 쓸 때 셰이더에 맞춰 전치한다.
void MakeSpotLightMatrices(FXMVECTOR position, FXMVECTOR direction,
                           XMMATRIX &view, XMMATRIX &projection) {
    // LookTo는 up과 direction의 외적으로 광원의 오른쪽 축을 만든다. 둘이
    // 평행하면(바로 위나 아래를 비추면) 외적이 0이라 축을 정할 수 없으므로,
    // 그때는 월드 x축을 up으로 쓴다.
    XMVECTOR up = XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f);
    if (std::abs(XMVectorGetX(XMVector3Dot(up, direction))) > 0.999f)
        up = XMVectorSet(1.0f, 0.0f, 0.0f, 0.0f);
    view = XMMatrixLookToLH(position, direction, up);

    // 그림자 맵은 정사각형이라 종횡비는 1이다. 그림자를 드리우는 구 10개가 모두
    // 맵 안에 들어와야 한다. 광원에서 보면 그림자 진 바닥은 그 구 뒤에 가려져
    // 있으므로, 구가 맵 안이면 그 그림자도 맵 안이다. 기본 광원 위치에서 필요한
    // 최소 FOV는 약 61°(뒷줄 왼쪽 구)이고, 광원을 옮길 여유를 두어 70°로 했다.
    // 넓힐수록 텍셀 하나가 덮는 바닥이 넓어진다(13.4는 120°).
    projection =
        XMMatrixPerspectiveFovLH(XMConvertToRadians(70.0f), 1.0f, 0.1f, 20.0f);
}

XMMATRIX MakeFlashlightWorld(FXMMATRIX lightView) {
    // LH 변환 후 렌즈 중심은 (0, 0, 1)이다. 먼저 원점에 놓고 길이를
    // 6에서 0.6으로 줄인 뒤 전방 +X를 광원 뷰의 +Z에 맞춘다.
    const XMMATRIX translation = XMMatrixTranslation(0.0f, 0.0f, -1.0f);
    const XMMATRIX scale = XMMatrixScaling(0.1f, 0.1f, 0.1f);
    const XMMATRIX rotationY = XMMatrixRotationY(XMConvertToRadians(-90.0f));

    // 광원 뷰의 역행렬로 렌즈와 전방 축을 월드 공간에 배치한다.
    const XMMATRIX inverseLightView = XMMatrixInverse(nullptr, lightView);
    return translation * scale * rotationY * inverseLightView;
}

} // namespace

Engine::~Engine() {
    // 이 객체가 해제하려는 리소스를 GPU가 아직 쓰고 있을 수 있다.
    if (m_fenceEvent) {
        try {
            WaitForGpu();
        } catch (const std::exception &error) {
            std::cerr << error.what() << std::endl;
        }
        CloseHandle(m_fenceEvent);
    }
    // ImGui가 가진 폰트 텍스처와 버퍼도 GPU가 다 쓴 뒤에 놓는다. 힙은 이 뒤에
    // 멤버 소멸 순서대로 해제된다.
    if (m_guiInitialized)
        ShutdownGui();
}

void Engine::Initialize(SceneKind sceneKind) {
    m_window = CreateAppWindow(kWidth, kHeight, L"ComputerGraphicsDX12");
    CreateDevice();
    CreateFrameResources();
    CreateCommandObjects();
    CreateGpuTimingQueries();
    CreateSwapChain();
    CreateRenderTargets();
    CreateDepthBuffer();
    CreateShadowMap();
    CreatePipeline();
    // 업로드 제출에 펜스 값을 붙여야 해서 펜스를 먼저 만든다.
    CreateFence();

    LoadResources(sceneKind);
    CreateTextureViews();
    CreateHdrTarget();
    InitializeGui();

    m_lastFrameTime = std::chrono::steady_clock::now();
}

// 하늘 구, 공유 텍스처, 선택 장면을 커맨드 리스트 한 번에 올린다. 완료를
// 기다리지 않고, 업로드 버퍼는 지연 해제 큐에 넘긴다.
void Engine::LoadResources(SceneKind sceneKind) {
    FrameResource &frame = m_frames[m_frameIndex];
    Check(frame.commandAllocator->Reset(), "ID3D12CommandAllocator::Reset");
    Check(m_commandList->Reset(frame.commandAllocator.Get(), nullptr),
          "ID3D12GraphicsCommandList::Reset");

    // GPU가 복사를 끝낼 때까지 업로드 버퍼를 살려 두는 목록이다.
    std::vector<ComPtr<ID3D12Resource>> uploadBuffers;

    m_skyMesh = Mesh::Create(m_device.Get(), m_commandList.Get(),
                             MakeSphere(1.0f, 96, 64), uploadBuffers);

    const std::filesystem::path folder =
        ExecutableDirectory() / "assets" / "textures";
    m_environmentMap = Texture::Load(
        m_device.Get(), m_commandList.Get(), folder / "kloofendal_specular.dds",
        uploadBuffers, {/*srgb=*/false, /*generateMips=*/false});
    m_irradianceMap = Texture::Load(
        m_device.Get(), m_commandList.Get(), folder / "kloofendal_diffuse.dds",
        uploadBuffers, {/*srgb=*/false, /*generateMips=*/false});
    // 흰색 255는 sRGB 디코딩 후에도 1이므로 모든 빈 칸에서 공유한다.
    m_defaultWhiteTexture = Texture::CreateSolidColor(
        m_device.Get(), m_commandList.Get(), 255, 255, 255, 255, uploadBuffers,
        /*srgb=*/true);

    if (sceneKind == SceneKind::SphereGrid) {
        m_scene = CreateDemoScene(m_device.Get(), m_commandList.Get(),
                                  uploadBuffers);
    } else {
        std::string modelName = "BoxTextured";
        if (sceneKind == SceneKind::NormalTangentMirrorTest)
            modelName = "NormalTangentMirrorTest";
        else if (sceneKind == SceneKind::DamagedHelmet)
            modelName = "DamagedHelmet";

        const std::filesystem::path modelPath =
            ExecutableDirectory() / "assets" / "models" / modelName /
            (modelName + ".gltf");
        m_scene = LoadGltfScene(m_device.Get(), m_commandList.Get(), modelPath,
                                uploadBuffers);

        if (sceneKind == SceneKind::NormalTangentMirrorTest) {
            // 실제 굴곡과 노멀 맵으로 표현할 평면이 나란히 보이도록 정면에서
            // 바라본다. 카메라 높이는 메시 경계의 중심에 맞춘다.
            m_camera = Camera({0.0f, -0.08f, -2.8f}, 0.0f, 0.0f);
            m_lighting.position = {-0.8f, 1.3f, -4.0f};
            m_lighting.target = {0.0f, -0.08f, 0.0f};
        } else if (sceneKind == SceneKind::DamagedHelmet) {
            // 바이저와 옆면이 함께 보이도록 메시 중심을 비스듬히 바라본다.
            m_camera = Camera({-1.1f, 0.45f, -2.6f}, std::atan2(1.1f, 2.8f),
                              std::atan2(0.45f, std::hypot(1.1f, 2.8f)));
            m_lighting.position = {-1.8f, 2.1f, -3.0f};
            m_lighting.target = {0.0f, 0.0f, 0.2f};
        } else {
            // 박스의 앞·옆·윗 세 면이 함께 보이도록 원점을 비스듬히 바라본다.
            m_camera = Camera({-1.6f, 1.2f, -2.0f}, std::atan2(1.6f, 2.0f),
                              std::atan2(1.2f, std::hypot(1.6f, 2.0f)));
            m_lighting.position = {-2.0f, 2.5f, -2.5f};
            m_lighting.target = {0.0f, 0.0f, 0.0f};
        }
    }

    m_flashlight = LoadGltfScene(
        m_device.Get(), m_commandList.Get(),
        ExecutableDirectory() / "assets/models/Flashlight/Flashlight.gltf",
        uploadBuffers);

    Check(m_commandList->Close(), "Close");
    ID3D12CommandList *commandLists[] = {m_commandList.Get()};
    m_commandQueue->ExecuteCommandLists(1, commandLists);

    // 업로드 제출을 이 칸의 한 프레임처럼 다룬다. GPU가 uploadFenceValue를
    // 지나야 이 칸의 할당자를 다시 Reset할 수 있고 업로드 버퍼도 놓을 수 있다.
    // 다음 칸으로 넘어가므로 첫 Render()는 쓴 적 없는 할당자로 기다리지 않고
    // 시작한다. GPU 쪽 순서는 같은 큐와 복사 뒤 배리어가 지킨다.
    const UINT64 uploadFenceValue = Signal();
    frame.fenceValue = uploadFenceValue;
    for (ComPtr<ID3D12Resource> &uploadBuffer : uploadBuffers)
        DeferRelease(std::move(uploadBuffer), uploadFenceValue);
    m_frameIndex = (m_frameIndex + 1) % kFrameCount;
}

int Engine::Run() {
    ShowWindow(m_window, SW_SHOW);

    MSG message = {};
    while (message.message != WM_QUIT) {
        if (PeekMessage(&message, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&message);
            DispatchMessage(&message);
        } else {
            Render();
        }
    }
    return static_cast<int>(message.wParam);
}

void Engine::CreateDevice() {
    UINT factoryFlags = 0;
    if (kEnableDebugLayer) {
        // 디바이스를 만들기 전에 켜야 한다.
        ComPtr<ID3D12Debug> debug;
        if (SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)))) {
            debug->EnableDebugLayer();
            factoryFlags |= DXGI_CREATE_FACTORY_DEBUG;
            ComPtr<ID3D12Debug1> debug1;
            if (kEnableGpuBasedValidation && SUCCEEDED(debug.As(&debug1)))
                debug1->SetEnableGPUBasedValidation(TRUE);
        } else {
            std::cerr << "D3D12 debug layer is not available." << std::endl;
        }
    }

    Check(CreateDXGIFactory2(factoryFlags, IID_PPV_ARGS(&m_factory)),
          "CreateDXGIFactory2");

    // 어댑터가 여러 개일 수 있어서 가장 빠른 것부터 요청한다.
    ComPtr<IDXGIAdapter1> adapter;
    for (UINT i = 0; m_factory->EnumAdapterByGpuPreference(
                         i, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,
                         IID_PPV_ARGS(adapter.ReleaseAndGetAddressOf())) !=
                     DXGI_ERROR_NOT_FOUND;
         ++i) {
        DXGI_ADAPTER_DESC1 description;
        Check(adapter->GetDesc1(&description), "GetDesc1");
        if (description.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)
            continue;

        if (SUCCEEDED(D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_11_0,
                                        IID_PPV_ARGS(&m_device)))) {
            std::wcout << L"Adapter: " << description.Description << std::endl;
            break;
        }
    }
    if (!m_device)
        throw std::runtime_error("No Direct3D 12 hardware adapter found.");

    if (kEnableDebugLayer) {
        ComPtr<ID3D12InfoQueue1> infoQueue;
        if (SUCCEEDED(m_device.As(&infoQueue))) {
            DWORD cookie = 0;
            infoQueue->RegisterMessageCallback(OnD3D12Message,
                                               D3D12_MESSAGE_CALLBACK_FLAG_NONE,
                                               nullptr, &cookie);
        }
    }
}

void Engine::CreateFrameResources() {
    for (FrameResource &frame : m_frames)
        frame.Create(m_device.Get(), kConstantBufferSize, kTimestampsPerFrame);
}

void Engine::CreateCommandObjects() {
    D3D12_COMMAND_QUEUE_DESC queueDesc = {};
    queueDesc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    Check(
        m_device->CreateCommandQueue(&queueDesc, IID_PPV_ARGS(&m_commandQueue)),
        "CreateCommandQueue");

    // 리스트는 하나면 충분하다. Reset할 때 붙인 할당자에 기록할 뿐이고,
    // 제출한 직후 바로 Reset할 수 있다.
    Check(m_device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT,
                                      m_frames[0].commandAllocator.Get(),
                                      nullptr, IID_PPV_ARGS(&m_commandList)),
          "CreateCommandList");

    // 커맨드 리스트는 열린 상태로 만들어지지만 Render()는 Reset()부터 한다.
    Check(m_commandList->Close(), "Close");
}

void Engine::CreateGpuTimingQueries() {
    // 프레임 칸마다 쿼리 힙에서 연속된 구간 하나를 사용한다.
    D3D12_QUERY_HEAP_DESC desc = {};
    desc.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
    desc.Count = kFrameCount * kTimestampsPerFrame;
    Check(m_device->CreateQueryHeap(&desc, IID_PPV_ARGS(&m_timestampHeap)),
          "Create timestamp query heap");
    Check(m_commandQueue->GetTimestampFrequency(&m_timestampFrequency),
          "GetTimestampFrequency");
    m_gpuPassMs.fill(-1.0);
}

void Engine::RecordTimestamp(TimedPass pass, Timestamp timestamp) {
    const UINT frameStart = m_frameIndex * kTimestampsPerFrame;
    const UINT passStart = static_cast<UINT>(pass) * kTimestampsPerPass;
    const UINT queryIndex =
        frameStart + passStart + static_cast<UINT>(timestamp);
    m_commandList->EndQuery(m_timestampHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP,
                           queryIndex);
}

void Engine::ReadGpuTimings(const FrameResource &frame) {
    // 렌더링 결과를 리드백에 복사한 제출만 읽는다.
    if (!frame.hasTimestampSubmission)
        return;

    UINT64 timestamps[kTimestampsPerFrame] = {};
    frame.ReadTimestamps(timestamps, kTimestampsPerFrame);

    // 틱 차이는 정수로 구한 뒤 double로 바꿔 정밀도를 보존한다.
    for (size_t i = 0; i < kTimedPassCount; i++) {
        m_gpuPassMs[i] =
            static_cast<double>(timestamps[i * 2 + 1] - timestamps[i * 2]) /
            m_timestampFrequency * 1000.0;
    }
}

void Engine::CreateSwapChain() {
    DXGI_SWAP_CHAIN_DESC1 desc = {};
    desc.Width = kWidth;
    desc.Height = kHeight;
    desc.Format = kBackBufferFormat;
    desc.SampleDesc.Count = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = kBackBufferCount;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;

    // Direct3D 12 스왑체인은 디바이스가 아니라 큐를 통해 Present한다.
    ComPtr<IDXGISwapChain1> swapChain;
    Check(m_factory->CreateSwapChainForHwnd(m_commandQueue.Get(), m_window,
                                            &desc, nullptr, nullptr,
                                            &swapChain),
          "CreateSwapChainForHwnd");

    // Alt+Enter를 받으려면 이 프로그램에 없는 리사이즈 경로가 필요하다.
    Check(m_factory->MakeWindowAssociation(m_window, DXGI_MWA_NO_ALT_ENTER),
          "MakeWindowAssociation");

    Check(swapChain.As(&m_swapChain), "IDXGISwapChain3");
    m_backBufferIndex = m_swapChain->GetCurrentBackBufferIndex();
}

void Engine::CreateRenderTargets() {
    // 백버퍼마다 톤 매핑용(_SRGB)과 ImGui용(_UNORM) RTV를 따로 둔다.
    // 백버퍼 뷰 4개 뒤에 HDR 텍스처용 RTV 하나를 둔다.
    D3D12_DESCRIPTOR_HEAP_DESC heapDesc = {};
    heapDesc.NumDescriptors = kHdrRtvSlot + 1;
    heapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    Check(m_device->CreateDescriptorHeap(&heapDesc, IID_PPV_ARGS(&m_rtvHeap)),
          "CreateDescriptorHeap");

    m_rtvDescriptorSize = m_device->GetDescriptorHandleIncrementSize(
        D3D12_DESCRIPTOR_HEAP_TYPE_RTV);

    for (UINT i = 0; i < kBackBufferCount; ++i) {
        Check(m_swapChain->GetBuffer(i, IID_PPV_ARGS(&m_renderTargets[i])),
              "GetBuffer");

        // 같은 UNORM 백버퍼에 장면용(_SRGB)과 ImGui용(_UNORM) 뷰를 각각
        // 만든다.
        D3D12_RENDER_TARGET_VIEW_DESC sceneRtvDesc = {};
        sceneRtvDesc.Format = kSceneRenderTargetFormat;
        sceneRtvDesc.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;

        D3D12_RENDER_TARGET_VIEW_DESC guiRtvDesc = {};
        guiRtvDesc.Format = kBackBufferFormat;
        guiRtvDesc.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;

        m_device->CreateRenderTargetView(m_renderTargets[i].Get(),
                                         &sceneRtvDesc, RtvHandle(i));
        m_device->CreateRenderTargetView(m_renderTargets[i].Get(), &guiRtvDesc,
                                         GuiRtvHandle(i));
    }
}

void Engine::CreateHdrTarget() {
    D3D12_HEAP_PROPERTIES heap = {};
    heap.Type = D3D12_HEAP_TYPE_DEFAULT;

    D3D12_RESOURCE_DESC desc = {};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Width = kWidth;
    desc.Height = kHeight;
    desc.DepthOrArraySize = 1;
    desc.MipLevels = 1;
    desc.Format = kHdrTargetFormat;
    desc.SampleDesc.Count = 1;
    desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    Check(m_device->CreateCommittedResource(
              &heap, D3D12_HEAP_FLAG_NONE, &desc,
              D3D12_RESOURCE_STATE_RENDER_TARGET, &kHdrClearValue,
              IID_PPV_ARGS(&m_hdrTarget)),
          "Create HDR render target");

    m_device->CreateRenderTargetView(m_hdrTarget.Get(), nullptr,
                                     RtvHandle(kHdrRtvSlot));
    m_hdrSrvSlot = AllocateSrvSlot();
    m_device->CreateShaderResourceView(m_hdrTarget.Get(), nullptr,
                                       SrvCpuHandle(m_hdrSrvSlot));
}

void Engine::CreateDepthBuffer() {
    // RTV처럼 DSV도 디스크립터 힙의 칸에 만든다. Clear와 OMSet은 리소스가
    // 아니라 이 칸(어떤 형식으로 어떻게 쓸지 적은 기록)을 받는다.
    // 칸 0은 이 깊이 버퍼, 칸 1은 그림자 맵(CreateShadowMapViews())이다.
    D3D12_DESCRIPTOR_HEAP_DESC heapDesc = {};
    heapDesc.NumDescriptors = kDsvHeapSize;
    heapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
    Check(m_device->CreateDescriptorHeap(&heapDesc, IID_PPV_ARGS(&m_dsvHeap)),
          "CreateDescriptorHeap");
    m_dsvDescriptorSize = m_device->GetDescriptorHandleIncrementSize(
        D3D12_DESCRIPTOR_HEAP_TYPE_DSV);

    // GPU만 쓰는 텍스처라 기본 힙에 둔다. 크기는 백버퍼와 같아야 한다.
    D3D12_HEAP_PROPERTIES heap = {};
    heap.Type = D3D12_HEAP_TYPE_DEFAULT;

    D3D12_RESOURCE_DESC desc = {};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Width = kWidth;
    desc.Height = kHeight;
    desc.DepthOrArraySize = 1;
    desc.MipLevels = 1;
    desc.Format = kDepthFormat;
    desc.SampleDesc.Count = 1;
    desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;

    // 매 프레임 1.0으로 지우므로, 같은 값을 최적화 클리어 값으로 알려 준다.
    D3D12_CLEAR_VALUE clearValue = {};
    clearValue.Format = kDepthFormat;
    clearValue.DepthStencil.Depth = 1.0f;

    // 깊이 쓰기 상태로 만들고 계속 그 상태로 둔다. 셰이더가 이 깊이 버퍼를
    // 읽는 패스가 없어서 배리어가 필요 없다. 셰이더가 읽는 깊이는 그림자 맵이
    // 따로 갖는다.
    Check(m_device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                                            D3D12_RESOURCE_STATE_DEPTH_WRITE,
                                            &clearValue,
                                            IID_PPV_ARGS(&m_depthBuffer)),
          "CreateCommittedResource");

    // 형식이 정해진 자원(D32_FLOAT)이라 desc 없이(nullptr) 자원 형식 그대로
    // 해석하는 DSV를 만든다.
    D3D12_CPU_DESCRIPTOR_HANDLE handle =
        m_dsvHeap->GetCPUDescriptorHandleForHeapStart();
    handle.ptr += SIZE_T(kMainDepthSlot) * m_dsvDescriptorSize;
    m_device->CreateDepthStencilView(m_depthBuffer.Get(), nullptr, handle);
}

void Engine::CreateShadowMap() {
    // 메인 깊이 버퍼처럼 GPU만 읽고 쓰는 텍스처라 기본 힙에 둔다.
    D3D12_HEAP_PROPERTIES heap = {};
    heap.Type = D3D12_HEAP_TYPE_DEFAULT;

    // 한 텍스처를 두 가지로 해석한다. 그림자 패스는 깊이(DSV)로 쓰고, 메시 PS는
    // float 값(SRV)으로 읽는다. 깊이 형식(D32_FLOAT)으로 만들면 SRV를 만들 수
    // 없고, 색 형식(R32_FLOAT)으로 만들면 DSV를 만들 수 없다. 그래서 자원은
    // "32비트 하나"라는 크기만 정한 TYPELESS로 만들고, 해석은 뷰마다 정한다
    // (13.4 [읽기 2]와 같다. 뷰는 CreateShadowMapViews()).
    D3D12_RESOURCE_DESC desc = {};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Width = kShadowMapSize;
    desc.Height = kShadowMapSize;
    desc.DepthOrArraySize = 1;
    desc.MipLevels = 1;
    desc.Format = DXGI_FORMAT_R32_TYPELESS;
    desc.SampleDesc.Count = 1;
    desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    // DSV를 만들 수 있게 한다. 이 플래그가 있어도 DENY_SHADER_RESOURCE를 같이
    // 주지 않았으므로 SRV도 만들 수 있다.
    desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;

    // 그림자 패스도 매 프레임 1.0으로 지운다. 최적화 클리어 값은 DSV가 쓸
    // 형식으로 적는다(자원 형식인 TYPELESS로는 적을 수 없다).
    D3D12_CLEAR_VALUE clearValue = {};
    clearValue.Format = kDepthFormat;
    clearValue.DepthStencil.Depth = 1.0f;

    // 프레임 경계에서의 상태(DEPTH_WRITE)로 만든다. 첫 프레임의 그림자 패스도
    // 이 상태에서 시작한다.
    Check(m_device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                                            D3D12_RESOURCE_STATE_DEPTH_WRITE,
                                            &clearValue,
                                            IID_PPV_ARGS(&m_shadowMap)),
          "CreateCommittedResource");
}

void Engine::CreatePipeline() {
    // 루트 시그니처는 셰이더가 받는 인자 목록이다.
    D3D12_ROOT_PARAMETER rootParameters[kRootHdrTexture + 1] = {};

    // 0: 드로우별 b0. 드로우마다 바뀌므로, 디스크립터를 거치지 않고 GPU
    // 주소를 바로 넘기는 루트 CBV로 둔다. VS가 행렬을, PS가 재질을 읽으므로
    // 모든 단계에 보이게 한다.
    D3D12_ROOT_PARAMETER &meshConstants = rootParameters[kRootMeshConstants];
    meshConstants.ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
    meshConstants.Descriptor.ShaderRegister = 0; // b0
    meshConstants.Descriptor.RegisterSpace = 0;
    meshConstants.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

    // 1: PS의 공유 테이블 t0~t2(irradiance, environment, shadowMap). 프레임마다
    // 한 번만 묶는다.
    D3D12_DESCRIPTOR_RANGE sharedRange = {};
    sharedRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    sharedRange.NumDescriptors = kSharedTableSize;
    sharedRange.BaseShaderRegister = 0; // t0
    sharedRange.RegisterSpace = 0;
    sharedRange.OffsetInDescriptorsFromTableStart = 0;

    D3D12_ROOT_PARAMETER &sharedTextures = rootParameters[kRootSharedTextures];
    sharedTextures.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    sharedTextures.DescriptorTable.NumDescriptorRanges = 1;
    sharedTextures.DescriptorTable.pDescriptorRanges = &sharedRange;
    sharedTextures.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

    // 2: 패스별 b1. VS가 행렬을, 메인 PS가 조명과 디버그 값을 읽는다.
    D3D12_ROOT_PARAMETER &passConstants = rootParameters[kRootPassConstants];
    passConstants.ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
    passConstants.Descriptor.ShaderRegister = 1; // b1
    passConstants.Descriptor.RegisterSpace = 0;
    passConstants.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

    // 루트 3은 재질 t3~t7을 가리킨다.
    D3D12_DESCRIPTOR_RANGE materialRange = {};
    materialRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    materialRange.NumDescriptors = kMaterialTableSize;
    materialRange.BaseShaderRegister = 3; // t3
    materialRange.RegisterSpace = 0;
    materialRange.OffsetInDescriptorsFromTableStart = 0;

    D3D12_ROOT_PARAMETER &materialTextures =
        rootParameters[kRootMaterialTextures];
    materialTextures.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    materialTextures.DescriptorTable.NumDescriptorRanges = 1;
    materialTextures.DescriptorTable.pDescriptorRanges = &materialRange;
    materialTextures.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

    // 4: 톤 매핑의 HDR 입력(t8). 톤 매핑 패스에서만 묶는다.
    D3D12_DESCRIPTOR_RANGE hdrRange = materialRange;
    hdrRange.NumDescriptors = 1;
    hdrRange.BaseShaderRegister = 8; // t8
    D3D12_ROOT_PARAMETER &hdrTexture = rootParameters[kRootHdrTexture];
    hdrTexture = materialTextures;
    hdrTexture.DescriptorTable.pDescriptorRanges = &hdrRange;

    // 바꿀 일이 없는 샘플러라 루트 시그니처에 정적 샘플러로 넣는다. 샘플러
    // 힙과 바인딩 호출이 필요 없다.
    D3D12_STATIC_SAMPLER_DESC samplers[2] = {};

    // s0: 일반 표면·환경 텍스처용. glTF의 sampler별 필터·래핑은 따로 파싱하지
    // 않고 삼선형 반복 샘플러 하나로 통일한다. 예를 들어 BoxTextured는
    // minFilter 9986(NEAREST_MIPMAP_LINEAR)을 지정하지만 여기서는 밉 안쪽도
    // 선형으로 거른다. 래핑(REPEAT, 10497)은 일치한다. LoadTextureView의
    // 경고와 달리 이 차이는 로그에 남지 않는다.
    D3D12_STATIC_SAMPLER_DESC &linearWrap = samplers[0];
    linearWrap.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
    linearWrap.AddressU = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
    linearWrap.AddressV = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
    linearWrap.AddressW = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
    linearWrap.MaxAnisotropy = 1;
    linearWrap.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
    linearWrap.MaxLOD = D3D12_FLOAT32_MAX;
    linearWrap.ShaderRegister = 0; // s0
    linearWrap.RegisterSpace = 0;
    linearWrap.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

    // 그림자 맵의 깊이와 셰이더가 넘긴 기준 깊이를 비교한다.
    // 맵 바깥의 텍셀은 테두리 색(흰색이므로 깊이 1)으로 비교한다.
    D3D12_STATIC_SAMPLER_DESC &shadowCompare = samplers[1];
    shadowCompare.Filter = D3D12_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
    shadowCompare.AddressU = D3D12_TEXTURE_ADDRESS_MODE_BORDER;
    shadowCompare.AddressV = D3D12_TEXTURE_ADDRESS_MODE_BORDER;
    shadowCompare.AddressW = D3D12_TEXTURE_ADDRESS_MODE_BORDER;
    shadowCompare.BorderColor = D3D12_STATIC_BORDER_COLOR_OPAQUE_WHITE;
    shadowCompare.MaxAnisotropy = 1;
    shadowCompare.ComparisonFunc = D3D12_COMPARISON_FUNC_LESS;
    shadowCompare.MaxLOD = D3D12_FLOAT32_MAX;
    shadowCompare.ShaderRegister = 1;
    shadowCompare.RegisterSpace = 0;
    shadowCompare.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

    D3D12_ROOT_SIGNATURE_DESC rootDesc = {};
    rootDesc.NumParameters = _countof(rootParameters);
    rootDesc.pParameters = rootParameters;
    // 위에서 채운 정적 샘플러 배열을 루트 시그니처에 함께 넘긴다.
    rootDesc.NumStaticSamplers = _countof(samplers);
    rootDesc.pStaticSamplers = samplers;
    rootDesc.Flags =
        D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;

    ComPtr<ID3DBlob> serialized;
    ComPtr<ID3DBlob> errors;
    const HRESULT hr = D3D12SerializeRootSignature(
        &rootDesc, D3D_ROOT_SIGNATURE_VERSION_1, &serialized, &errors);
    if (errors) {
        std::cerr << static_cast<const char *>(errors->GetBufferPointer())
                  << std::endl;
    }
    Check(hr, "D3D12SerializeRootSignature");

    Check(m_device->CreateRootSignature(0, serialized->GetBufferPointer(),
                                        serialized->GetBufferSize(),
                                        IID_PPV_ARGS(&m_rootSignature)),
          "CreateRootSignature");

    // 모든 패스가 같은 루트 시그니처를 쓰고, 상태만 다른 PSO를 하나씩 갖는다.

    // 그림자 패스는 광원 시점에서 장면을 그려 깊이만 남긴다. 13.4는
    // depthOnlyPSO와 흰색만 내는 DepthOnlyPS를 썼다. DX12의 PSO는 셰이더와 고정
    // 기능 상태뿐 아니라, 그릴 때 묶일 렌더 타깃과 DSV의 수와 형식까지 미리
    // 정한다.
    // - VS는 메시 VS를 그대로 쓴다. b0의 view, projection 자리에 광원 행렬이
    //   들어오면 광원 시점의 클립 좌표가 나온다.
    // - 깊이는 래스터화가 SV_POSITION에서 구하고 출력 병합기가 테스트하고
    //   쓰므로 PS가 없다.
    // - 렌더 타깃 없이 DSV만 묶어 그리므로 렌더 타깃 형식은 UNKNOWN(0개)이다.
    // - DSV 형식은 그림자 맵 DSV(CreateShadowMapViews())와 같은 D32_FLOAT다.
    PipelineSettings shadow;
    shadow.vertexShader = "MeshVertexShader.cso";
    shadow.pixelShader = nullptr;
    m_shadowPipeline =
        CreateGraphicsPipeline(m_device.Get(), m_rootSignature.Get(),
                               DXGI_FORMAT_UNKNOWN, kDepthFormat, shadow);

    // 하늘은 맨 먼저 깊이 없이 그리고, 구 안에서 보므로 안쪽 면(뒷면)을
    // 남기도록 앞면을 버린다.
    PipelineSettings sky;
    sky.vertexShader = "SkyVertexShader.cso";
    sky.pixelShader = "SkyPixelShader.cso";
    sky.cullMode = D3D12_CULL_MODE_FRONT;
    sky.depthEnable = false;
    m_skyPipeline =
        CreateGraphicsPipeline(m_device.Get(), m_rootSignature.Get(),
                               kHdrTargetFormat, kDepthFormat, sky);

    PipelineSettings mesh;
    mesh.vertexShader = "MeshVertexShader.cso";
    mesh.pixelShader = "MeshPixelShader.cso";
    m_meshPipeline =
        CreateGraphicsPipeline(m_device.Get(), m_rootSignature.Get(),
                               kHdrTargetFormat, kDepthFormat, mesh);

    PipelineSettings toneMap;
    toneMap.vertexShader = "FullscreenVertexShader.cso";
    toneMap.pixelShader = "ToneMapPixelShader.cso";
    toneMap.cullMode = D3D12_CULL_MODE_NONE;
    toneMap.depthEnable = false;
    toneMap.vertexInput = false;
    m_toneMapPipeline = CreateGraphicsPipeline(
        m_device.Get(), m_rootSignature.Get(), kSceneRenderTargetFormat,
        DXGI_FORMAT_UNKNOWN, toneMap);
}

void Engine::CreateFence() {
    Check(
        m_device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&m_fence)),
        "CreateFence");

    m_fenceEvent = CreateEvent(nullptr, FALSE, FALSE, nullptr);
    if (!m_fenceEvent)
        Check(HRESULT_FROM_WIN32(GetLastError()), "CreateEvent");
}

void Engine::CreateTextureViews() {
    // 셰이더가 실행 중에 읽는 칸이라 SHADER_VISIBLE 힙이어야 한다. RTV, DSV
    // 힙과 달리 GPU 핸들로도 가리킬 수 있다.
    D3D12_DESCRIPTOR_HEAP_DESC heapDesc = {};
    heapDesc.NumDescriptors = kSrvHeapSize;
    heapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    heapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    Check(m_device->CreateDescriptorHeap(&heapDesc, IID_PPV_ARGS(&m_srvHeap)),
          "CreateDescriptorHeap");

    m_srvDescriptorSize = m_device->GetDescriptorHandleIncrementSize(
        D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

    // 0~2번은 공유 테이블(t0~t2)이다.
    m_irradianceMap.CreateShaderResourceView(m_device.Get(),
                                             SrvCpuHandle(kIrradianceMapSlot));
    m_environmentMap.CreateShaderResourceView(
        m_device.Get(), SrvCpuHandle(kEnvironmentMapSlot));
    CreateShadowMapViews();

    // 재질마다 연속 5칸을 채운다. 빈 칸은 같은 흰색 리소스를 가리킨다.
    m_nextSrvSlot = kLinearSrvStart;
    m_itemTableStarts = CreateMaterialTables(m_scene);
    m_flashlightTableStarts = CreateMaterialTables(m_flashlight);
}

std::vector<UINT> Engine::CreateMaterialTables(const Scene &scene) {
    std::vector<UINT> starts;
    starts.reserve(scene.items.size());
    // 구 격자처럼 상수만 다른 항목은 테이블 하나를 공유한다.
    using TableKey = std::array<std::size_t, kMaterialTableSize>;
    // 같은 인덱스도 장면마다 다른 텍스처를 가리킬 수 있다.
    std::map<TableKey, UINT> tables;
    for (const SceneItem &item : scene.items) {
        const MaterialTextures &maps = item.textures;
        const TableKey key = {maps.baseColor, maps.metallicRoughness,
                              maps.emissive, maps.occlusion, maps.normal};
        const auto [table, inserted] = tables.emplace(key, m_nextSrvSlot);
        if (inserted) {
            for (std::size_t index : key) {
                const Texture &texture = index == kNoTexture
                                             ? m_defaultWhiteTexture
                                             : scene.textures[index];
                const UINT slot = AllocateSrvSlot();
                texture.CreateShaderResourceView(m_device.Get(),
                                                 SrvCpuHandle(slot));
            }
        }
        starts.push_back(table->second);
    }
    return starts;
}

UINT Engine::AllocateSrvSlot() {
    if (m_nextSrvSlot >= kSrvHeapSize)
        throw std::runtime_error("SRV descriptor heap capacity exceeded.");
    return m_nextSrvSlot++;
}

D3D12_CPU_DESCRIPTOR_HANDLE Engine::SrvCpuHandle(UINT slot) const {
    D3D12_CPU_DESCRIPTOR_HANDLE handle =
        m_srvHeap->GetCPUDescriptorHandleForHeapStart();
    handle.ptr += SIZE_T(slot) * m_srvDescriptorSize;
    return handle;
}

D3D12_GPU_DESCRIPTOR_HANDLE Engine::SrvGpuHandle(UINT slot) const {
    D3D12_GPU_DESCRIPTOR_HANDLE handle =
        m_srvHeap->GetGPUDescriptorHandleForHeapStart();
    handle.ptr += UINT64(slot) * m_srvDescriptorSize;
    return handle;
}

D3D12_CPU_DESCRIPTOR_HANDLE Engine::RtvHandle(UINT slot) const {
    D3D12_CPU_DESCRIPTOR_HANDLE handle =
        m_rtvHeap->GetCPUDescriptorHandleForHeapStart();
    handle.ptr += SIZE_T(slot) * m_rtvDescriptorSize;
    return handle;
}

D3D12_CPU_DESCRIPTOR_HANDLE Engine::GuiRtvHandle(UINT backBufferIndex) const {
    return RtvHandle(kBackBufferCount + backBufferIndex);
}

// 그림자 맵 자원(m_shadowMap)은 CreateShadowMap()이 R32_TYPELESS로 만들었다.
// 크기만 "32비트 하나"로 정하고 해석은 뷰에 맡긴 것이다. 같은 메모리를 다르게
// 해석하는 뷰 두 개를 각자의 힙 칸에 쓴다. 뷰 하나에는 "어느 자원을"과
// "어떻게 해석하나"가 함께 들어간다. 자원이 TYPELESS라 desc 대신 nullptr를
// 넘기면(CreateDepthBuffer()처럼 "자원 형식 그대로") 실패하고, D32_FLOAT는
// DSV 전용 형식이라 SRV에 쓸 수 없다.
//
// 디스크립터는 참조 카운트가 없는 바이트라, 칸을 써도 자원을 붙잡지 않는다.
// m_shadowMap이 엔진과 수명이 같아서 문제가 없다.
void Engine::CreateShadowMapViews() {
    // SRV: 메시 PS가 t2에서 float 하나로 읽을 때의 해석이다.
    D3D12_SHADER_RESOURCE_VIEW_DESC desc = {};
    desc.Format = DXGI_FORMAT_R32_FLOAT;
    desc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    desc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    desc.Texture2D.MipLevels = 1;

    m_device->CreateShaderResourceView(m_shadowMap.Get(), &desc,
                                       SrvCpuHandle(kShadowMapSlot));

    // DSV: 그림자 패스가 깊이를 쓸 때의 해석이다.
    D3D12_DEPTH_STENCIL_VIEW_DESC dsvDesc = {};
    dsvDesc.Format = DXGI_FORMAT_D32_FLOAT;
    dsvDesc.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
    dsvDesc.Flags = D3D12_DSV_FLAG_NONE;

    D3D12_CPU_DESCRIPTOR_HANDLE dsv =
        m_dsvHeap->GetCPUDescriptorHandleForHeapStart();
    dsv.ptr += SIZE_T(kShadowDepthSlot) * m_dsvDescriptorSize;
    m_device->CreateDepthStencilView(m_shadowMap.Get(), &dsvDesc, dsv);
}

void Engine::InitializeGui() {
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    // 창 위치를 imgui.ini로 남기지 않는다.
    ImGui::GetIO().IniFilename = nullptr;
    ImGui_ImplWin32_Init(m_window);

    // 폰트 텍스처의 생성, 업로드, SRV 쓰기는 백엔드가 한다. 엔진은 SRV를 쓸 힙
    // 칸만 정해 준다. 백엔드는 그릴 때 SetDescriptorHeaps를 하지 않으므로,
    // 이 칸은 Render()가 프레임마다 묶는 m_srvHeap 안에 있어야 한다.
    ImGui_ImplDX12_InitInfo info;
    info.Device = m_device.Get();
    info.CommandQueue = m_commandQueue.Get();
    // 백엔드는 정점, 인덱스 버퍼를 이 수만큼 돌려 쓴다. 엔진이 같은 칸의 펜스
    // 값을 기다린 뒤 기록하므로 프레임 수를 맞추면 GPU가 읽는 버퍼를 덮어쓰지
    // 않는다.
    info.NumFramesInFlight = kFrameCount;
    info.RTVFormat = kBackBufferFormat;
    // 깊이 버퍼가 묶인 채로 그리므로 PSO의 DSV 형식을 맞춘다. 깊이 테스트는
    // 백엔드 PSO가 끈다.
    info.DSVFormat = kDepthFormat;
    info.UserData = this;
    info.SrvDescriptorHeap = m_srvHeap.Get();
    // 1.92 백엔드는 폰트 아틀라스를 첫 RenderDrawData에서 만들고, 아틀라스가
    // 커지면 새 텍스처의 칸을 먼저 받은 뒤 옛 텍스처를 GPU가 다 쓰고 나서
    // 돌려준다. 폰트 칸은 하나뿐이라, 쓰는 중인 칸을 또 달라고 하면 덮어쓰지
    // 않고 멈춘다. 덮어쓰면 진행 중인 프레임이 읽는 칸이 바뀐다.
    info.SrvDescriptorAllocFn = [](ImGui_ImplDX12_InitInfo *info,
                                   D3D12_CPU_DESCRIPTOR_HANDLE *cpuHandle,
                                   D3D12_GPU_DESCRIPTOR_HANDLE *gpuHandle) {
        Engine *engine = static_cast<Engine *>(info->UserData);
        if (engine->m_guiFontSlotUsed)
            throw std::runtime_error(
                "ImGui asked for a second SRV slot; only one is reserved");
        engine->m_guiFontSlotUsed = true;
        const UINT offset = kGuiFontSlot * engine->m_srvDescriptorSize;
        *cpuHandle = engine->m_srvHeap->GetCPUDescriptorHandleForHeapStart();
        cpuHandle->ptr += offset;
        *gpuHandle = engine->m_srvHeap->GetGPUDescriptorHandleForHeapStart();
        gpuHandle->ptr += offset;
    };
    info.SrvDescriptorFreeFn = [](ImGui_ImplDX12_InitInfo *info,
                                  D3D12_CPU_DESCRIPTOR_HANDLE,
                                  D3D12_GPU_DESCRIPTOR_HANDLE) {
        static_cast<Engine *>(info->UserData)->m_guiFontSlotUsed = false;
    };
    if (!ImGui_ImplDX12_Init(&info))
        throw std::runtime_error("ImGui_ImplDX12_Init failed");
    m_guiInitialized = true;
}

void Engine::ShutdownGui() {
    ImGui_ImplDX12_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    m_guiInitialized = false;
}

void Engine::BuildGui() {
    ImGui_ImplDX12_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();

    ImGui::SetNextWindowPos(ImVec2(10.0f, 10.0f), ImGuiCond_FirstUseEver);
    ImGui::Begin("Scene", nullptr, ImGuiWindowFlags_AlwaysAutoResize);
    const ImGuiIO &io = ImGui::GetIO();
    ImGui::Text("%.1f FPS (%.2f ms)", io.Framerate, 1000.0f / io.Framerate);
    ImGui::Text("Pending releases %zu", m_pendingReleases.size());

    constexpr std::array passNames = {"Shadow", "Sky", "Mesh", "Tone map",
                                      "ImGui"};
    static_assert(passNames.size() == kTimedPassCount);
    for (UINT pass = 0; pass < kTimedPassCount; ++pass) {
        if (m_gpuPassMs[pass] < 0.0)
            ImGui::TextDisabled("%s: -- ms", passNames[pass]);
        else
            ImGui::Text("%s: %.3f ms", passNames[pass], m_gpuPassMs[pass]);
    }

    ImGui::Separator();
    XMFLOAT3 position;
    XMStoreFloat3(&position, m_camera.Position());
    ImGui::Text("Position %.2f %.2f %.2f", position.x, position.y, position.z);
    ImGui::Text("Yaw %.1f  Pitch %.1f", XMConvertToDegrees(m_camera.Yaw()),
                XMConvertToDegrees(m_camera.Pitch()));
    ImGui::TextDisabled("Hold RMB to look, WASD/QE to move, Shift: fast");

    // 조명이다. View를 Final 말고 다른 것으로 바꾸면 중간값 하나만 색으로
    // 보여 준다. Spot factor는 원뿔 감쇠, Shadow factor는 그림자 판정(1은 빛,
    // 0은 그림자)이다.
    ImGui::Separator();
    LightingSettings &lighting = m_lighting;
    ImGui::Combo("View", &lighting.debugView,
                 "Final\0F (Fresnel)\0D (GGX)\0G (Smith)\0kDiffuse\0"
                 "Diffuse BRDF\0Specular BRDF\0BRDF\0Spot factor\0"
                 "Shadow factor\0Base color\0Normal map\0World normal\0"
                 "Metallic\0Roughness\0AO\0Emissive\0");
    ImGui::Checkbox("Force mip 0", &lighting.forceMipZero);
    ImGui::Checkbox("Show flashlight", &m_showFlashlight);
    ImGui::DragFloat3("Light position", &lighting.position.x, 0.02f);
    ImGui::DragFloat3("Light target", &lighting.target.x, 0.02f);
    ImGui::ColorEdit3("Light color", &lighting.color.x);
    ImGui::SliderFloat("Light intensity", &lighting.intensity, 0.0f, 20.0f,
                       "%.2f");
    ImGui::SliderFloat("Spot power", &lighting.spotPower, 1.0f, 128.0f, "%.1f",
                       ImGuiSliderFlags_Logarithmic);
    ImGui::SliderFloat("Fall-off start", &lighting.fallOffStart, 0.0f,
                       lighting.fallOffEnd, "%.1f");
    ImGui::SliderFloat("Fall-off end", &lighting.fallOffEnd,
                       lighting.fallOffStart + 0.1f, 50.0f, "%.1f");
    ImGui::End();

    ImGui::Render();
}

void Engine::UpdateCamera(float deltaSeconds) {
    // 마우스 1픽셀에 도는 각도(라디안)와 초당 이동 거리다.
    constexpr float kLookSensitivity = 0.003f;
    constexpr float kMoveSpeed = 2.0f;
    constexpr float kFastMultiplier = 3.0f;

    const ImGuiIO &io = ImGui::GetIO();

    // 오른쪽 버튼을 ImGui 창 밖에서 눌렀을 때만 둘러보기를 시작한다. 커서를
    // 숨기고 누른 자리에 붙잡아 두어, 화면 끝에 닿아도 계속 돌 수 있게 한다.
    if (!m_mouseLook && ImGui::IsMouseClicked(ImGuiMouseButton_Right) &&
        !io.WantCaptureMouse) {
        GetCursorPos(&m_mouseLookAnchor);
        SetCapture(m_window);
        ShowCursor(FALSE);
        m_mouseLook = true;
    }
    if (m_mouseLook) {
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Right)) {
            ReleaseCapture();
            ShowCursor(TRUE);
            m_mouseLook = false;
        } else {
            POINT cursor;
            GetCursorPos(&cursor);
            SetCursorPos(m_mouseLookAnchor.x, m_mouseLookAnchor.y);
            // 화면 y는 아래로 커지고 pitch > 0은 숙이는 쪽이라 부호가 같다.
            m_camera.Rotate(
                float(cursor.x - m_mouseLookAnchor.x) * kLookSensitivity,
                float(cursor.y - m_mouseLookAnchor.y) * kLookSensitivity);
        }
    }

    if (io.WantCaptureKeyboard)
        return;
    const auto axis = [](ImGuiKey positive, ImGuiKey negative) {
        return float(ImGui::IsKeyDown(positive)) -
               float(ImGui::IsKeyDown(negative));
    };
    float distance = kMoveSpeed * deltaSeconds;
    if (ImGui::IsKeyDown(ImGuiMod_Shift))
        distance *= kFastMultiplier;
    m_camera.Move(axis(ImGuiKey_W, ImGuiKey_S) * distance,
                  axis(ImGuiKey_D, ImGuiKey_A) * distance,
                  axis(ImGuiKey_E, ImGuiKey_Q) * distance);
}

void Engine::Transition(ID3D12Resource *resource, D3D12_RESOURCE_STATES before,
                        D3D12_RESOURCE_STATES after) {
    D3D12_RESOURCE_BARRIER barrier = {};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = resource;
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barrier.Transition.StateBefore = before;
    barrier.Transition.StateAfter = after;
    m_commandList->ResourceBarrier(1, &barrier);
}

void Engine::Render() {
    // UI와 입력은 CPU 쪽 일이라 펜스 대기와 상관없다. 체크박스와 입력이 장면
    // 시각과 카메라를 바꾸므로 장면을 기록하기 전에 처리한다.
    const auto now = std::chrono::steady_clock::now();
    // 창을 끌고 있던 동안처럼 프레임이 오래 멈췄다면 한 번에 멀리 가지 않게
    // 자른다.
    const float deltaSeconds = std::min(
        std::chrono::duration<float>(now - m_lastFrameTime).count(), 0.1f);
    m_lastFrameTime = now;
    BuildGui();
    // Esc는 창 닫기 버튼과 같은 WM_CLOSE 경로로 보내, 루프를 빠져나와 GPU
    // 대기와 자원 해제를 거쳐 끝나게 한다. ImGui 입력 칸을 편집하던 중의 Esc는
    // 편집 취소라서 종료하지 않는다.
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) &&
        !ImGui::GetIO().WantCaptureKeyboard)
        PostMessage(m_window, WM_CLOSE, 0, 0);
    UpdateCamera(deltaSeconds);

    // 이 칸은 kFrameCount 프레임 전에 마지막으로 제출됐다. GPU가 그 제출을
    // 지나간 뒤에야 할당자와 상수 버퍼를 다시 쓸 수 있다.
    FrameResource &frame = m_frames[m_frameIndex];
    WaitForFenceValue(frame.fenceValue);
    ReadGpuTimings(frame);
    frame.ResetConstants();
    // 업로드 버퍼처럼 GPU가 다 쓴 리소스를 놓는다. 큐가 비어 있으면 아무 일도
    // 하지 않는다.
    ReleaseCompletedResources();

    // 커맨드 리스트는 그림자 PSO로 시작한다.
    Check(frame.commandAllocator->Reset(), "ID3D12CommandAllocator::Reset");
    Check(m_commandList->Reset(frame.commandAllocator.Get(),
                               m_shadowPipeline.Get()),
          "ID3D12GraphicsCommandList::Reset");

    // 엔진 패스가 공유하는 루트 시그니처와 힙을 묶는다. ImGui 백엔드는
    // 마지막 패스에서 자체 루트 시그니처를 묶는다.
    m_commandList->SetGraphicsRootSignature(m_rootSignature.Get());

    // 공유 텍스처 테이블(t0~t2)은 모든 드로우가 같으므로 프레임마다 한 번만
    // 묶는다. 테이블은 묶인 셰이더 가시 힙 안의 칸을 가리키므로 힙을 먼저
    // 묶는다. 그림자 패스 동안 t2의 그림자 맵은 아직 깊이를 쓰는 상태지만,
    // 그림자 패스에는 PS가 없으므로 상태가 맞아야 하는 때는 메인 메시 드로우다.
    ID3D12DescriptorHeap *heaps[] = {m_srvHeap.Get()};
    m_commandList->SetDescriptorHeaps(1, heaps);
    m_commandList->SetGraphicsRootDescriptorTable(
        kRootSharedTextures, SrvGpuHandle(kIrradianceMapSlot));
    m_commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

    const XMVECTOR eye = m_camera.Position();
    const XMMATRIX view = m_camera.View();
    const XMMATRIX projection =
        XMMatrixPerspectiveFovLH(2.0f * std::atan(0.5f / 0.8f),
                                 float(kWidth) / float(kHeight), 0.01f, 100.0f);

    // 스포트라이트는 위치와 겨눈 점으로 방향을 정한다. 두 점이 겹치면 방향이
    // 없으므로 바로 아래를 겨눈다.
    const XMVECTOR lightPosition = XMLoadFloat3(&m_lighting.position);
    XMVECTOR lightDirection = XMLoadFloat3(&m_lighting.target) - lightPosition;
    if (XMVectorGetX(XMVector3LengthSq(lightDirection)) < 1e-8f)
        lightDirection = XMVectorSet(0.0f, -1.0f, 0.0f, 0.0f);
    lightDirection = XMVector3Normalize(lightDirection);

    // 그림자 VS는 광원 행렬로 깊이를 그리고, 메인 PS는 그 두 행렬을 합친
    // spotLight.viewProj로 픽셀을 그림자 맵에 다시 투영한다.
    XMMATRIX lightView;
    XMMATRIX lightProjection;
    MakeSpotLightMatrices(lightPosition, lightDirection, lightView,
                          lightProjection);

    // ---- 1. 그림자 패스: 광원 시점의 깊이를 그림자 맵에 남긴다 ----
    RecordTimestamp(TimedPass::Shadow, Timestamp::Begin);
    // 13.4 [읽기 3]의 쓰기 단계다. 그림자 맵은 프레임 경계에서 늘 DEPTH_WRITE
    // 상태이므로 배리어 없이 바로 깊이를 쓴다. PSO는 Reset할 때
    // m_shadowPipeline으로 시작했다. 아래 메인 패스가 자기 타깃, 뷰포트, PSO를
    // 다시 묶으므로 이 패스가 바꾼 것을 되돌릴 필요는 없다.
    D3D12_CPU_DESCRIPTOR_HANDLE shadowDsv =
        m_dsvHeap->GetCPUDescriptorHandleForHeapStart();
    shadowDsv.ptr += SIZE_T(kShadowDepthSlot) * m_dsvDescriptorSize;

    // 깊이 테스트는 LESS(가까운 것이 남음)라 가장 먼 값 1로 지운다. s1이 맵
    // 밖에서 돌려주는 깊이(1)와도 같아서, "아무 표면도 없음"의 뜻이 맞는다.
    m_commandList->ClearDepthStencilView(shadowDsv, D3D12_CLEAR_FLAG_DEPTH,
                                         1.0f, 0, 0, nullptr);

    // 렌더 타깃 없이 DSV만 묶는다(그림자 PSO의 렌더 타깃 0개와 짝이다).
    m_commandList->OMSetRenderTargets(0, nullptr, FALSE, &shadowDsv);

    // 래스터화가 백버퍼가 아니라 그림자 맵 전체를 덮게 한다.
    const D3D12_VIEWPORT shadowViewport = {
        0.0f, 0.0f, float(kShadowMapSize), float(kShadowMapSize), 0.0f, 1.0f};
    const D3D12_RECT shadowScissor = {0, 0, LONG(kShadowMapSize),
                                      LONG(kShadowMapSize)};
    m_commandList->RSSetViewports(1, &shadowViewport);
    m_commandList->RSSetScissorRects(1, &shadowScissor);

    // 그림자 드로우 모두가 광원 행렬을 담은 b1 한 벌을 읽는다.
    PassConstants shadowPass = {};
    XMStoreFloat4x4(&shadowPass.view, XMMatrixTranspose(lightView));
    XMStoreFloat4x4(&shadowPass.projection, XMMatrixTranspose(lightProjection));
    const D3D12_GPU_VIRTUAL_ADDRESS shadowPassAddress =
        frame.WriteConstants(&shadowPass, sizeof(shadowPass));
    m_commandList->SetGraphicsRootConstantBufferView(kRootPassConstants,
                                                     shadowPassAddress);
    DrawScene(frame, m_scene);
    RecordTimestamp(TimedPass::Shadow, Timestamp::End);

    // 그림자 맵을 쓰기에서 읽기로 바꾼다. 위 그림자 패스가 깊이를 다 쓴 뒤,
    // 아래 메시 PS가 t2로 읽기 전이다. DX11은 같은 텍스처를 DSV에서 풀고
    // SRV로 묶기만 하면 런타임이 위험을 알아서 막았다(13.4 [읽기 5]). DX12는
    // 앱이 배리어로 알린다.
    Transition(m_shadowMap.Get(), D3D12_RESOURCE_STATE_DEPTH_WRITE,
               D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);

    // ---- 2. 메인 패스: 카메라 시점에서 HDR 장면을 그린다 ----
    const D3D12_CPU_DESCRIPTOR_HANDLE hdrRtv = RtvHandle(kHdrRtvSlot);
    D3D12_CPU_DESCRIPTOR_HANDLE dsv =
        m_dsvHeap->GetCPUDescriptorHandleForHeapStart();
    dsv.ptr += SIZE_T(kMainDepthSlot) * m_dsvDescriptorSize;

    // 깊이는 가장 먼 값(1.0)으로 지워서, 처음 그리는 픽셀은 항상 통과하게 한다.
    m_commandList->ClearRenderTargetView(hdrRtv, kHdrClearValue.Color, 0,
                                         nullptr);
    m_commandList->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0,
                                         0, nullptr);
    m_commandList->OMSetRenderTargets(1, &hdrRtv, FALSE, &dsv);

    const D3D12_VIEWPORT viewport = {
        0.0f, 0.0f, static_cast<float>(kWidth), static_cast<float>(kHeight),
        0.0f, 1.0f};
    const D3D12_RECT scissor = {0, 0, static_cast<LONG>(kWidth),
                                static_cast<LONG>(kHeight)};
    m_commandList->RSSetViewports(1, &viewport);
    m_commandList->RSSetScissorRects(1, &scissor);

    // 카메라 b1은 새 주소에 쓰고 하늘부터 메인 메시까지 공유한다.
    PassConstants cameraPass = {};
    XMStoreFloat4x4(&cameraPass.view, XMMatrixTranspose(view));
    XMStoreFloat4x4(&cameraPass.projection, XMMatrixTranspose(projection));
    XMStoreFloat3(&cameraPass.eyeWorld, eye);
    cameraPass.debugView = m_lighting.debugView;
    SpotLight &spot = cameraPass.spotLight;
    spot.position = m_lighting.position;
    XMStoreFloat3(&spot.radiance,
                  XMLoadFloat3(&m_lighting.color) * m_lighting.intensity);
    spot.fallOffStart = m_lighting.fallOffStart;
    spot.fallOffEnd = m_lighting.fallOffEnd;
    XMStoreFloat3(&spot.direction, lightDirection);
    spot.spotPower = m_lighting.spotPower;
    XMStoreFloat4x4(&spot.viewProj,
                    XMMatrixTranspose(lightView * lightProjection));
    cameraPass.forceMipZero = m_lighting.forceMipZero ? 1 : 0;
    const D3D12_GPU_VIRTUAL_ADDRESS cameraPassAddress =
        frame.WriteConstants(&cameraPass, sizeof(cameraPass));
    m_commandList->SetGraphicsRootConstantBufferView(kRootPassConstants,
                                                     cameraPassAddress);

    // 하늘: 맨 먼저 깊이 없이 그린다. 뷰에서 이동을 빼서 하늘 구가 늘 카메라
    // 중심에 있게 하면, 카메라가 움직여도 하늘은 무한히 먼 것처럼 따라온다.
    // 반지름 1 구를 10배로 키워 near(0.01)와 far(100) 사이에 둔다.
    RecordTimestamp(TimedPass::Sky, Timestamp::Begin);
    m_commandList->SetPipelineState(m_skyPipeline.Get());
    DrawMesh(frame, m_skyMesh,
             MakeMeshConstants(XMMatrixScaling(10.0f, 10.0f, 10.0f)));
    RecordTimestamp(TimedPass::Sky, Timestamp::End);

    // 구 격자와 바닥(또는 glTF 장면). 깊이 테스트가 있어서 그리는 순서와
    // 상관없이 카메라에 가까운 것이 남는다. 하늘은 깊이를 쓰지 않았으므로 깊이
    // 버퍼는 클리어 값 그대로이고, 이 메시들은 하늘 위에 덮인다. 메시 PS가
    // 그림자 맵(t2)과 재질 텍스처(t3~t7)를 읽는 것은 여기서부터다.
    RecordTimestamp(TimedPass::Mesh, Timestamp::Begin);
    m_commandList->SetPipelineState(m_meshPipeline.Get());
    DrawScene(frame, m_scene, &m_itemTableStarts);
    // 손전등은 메인 패스에서만 그려 깊이 테스트를 유지한다.
    if (m_showFlashlight) {
        const XMMATRIX world = MakeFlashlightWorld(lightView);
        DrawScene(frame, m_flashlight, &m_flashlightTableStarts, &world);
    }
    RecordTimestamp(TimedPass::Mesh, Timestamp::End);

    // ---- 3. 톤 매핑 패스: HDR 텍스처를 읽어 백버퍼에 쓴다 ----
    RecordTimestamp(TimedPass::ToneMap, Timestamp::Begin);
    Transition(m_hdrTarget.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET,
               D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    ID3D12Resource *backBuffer = m_renderTargets[m_backBufferIndex].Get();
    Transition(backBuffer, D3D12_RESOURCE_STATE_PRESENT,
               D3D12_RESOURCE_STATE_RENDER_TARGET);
    const D3D12_CPU_DESCRIPTOR_HANDLE toneMapRtv = RtvHandle(m_backBufferIndex);
    m_commandList->OMSetRenderTargets(1, &toneMapRtv, FALSE, nullptr);
    m_commandList->SetPipelineState(m_toneMapPipeline.Get());
    m_commandList->SetGraphicsRootDescriptorTable(kRootHdrTexture,
                                                 SrvGpuHandle(m_hdrSrvSlot));
    m_commandList->DrawInstanced(3, 1, 0, 0);
    // 다음 프레임이 같은 HDR 텍스처에 다시 그릴 수 있게 전환한다.
    Transition(m_hdrTarget.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
               D3D12_RESOURCE_STATE_RENDER_TARGET);
    RecordTimestamp(TimedPass::ToneMap, Timestamp::End);

    // ---- 4. ImGui 패스 ----
    // ImGui는 sRGB 색을 출력하므로 같은 백버퍼의 _UNORM RTV로 뷰만 바꾼다.
    // 리소스 상태(RENDER_TARGET)는 그대로라 배리어와 클리어가 필요 없다.
    const D3D12_CPU_DESCRIPTOR_HANDLE guiRtv = GuiRtvHandle(m_backBufferIndex);
    RecordTimestamp(TimedPass::Gui, Timestamp::Begin);
    m_commandList->OMSetRenderTargets(1, &guiRtv, FALSE, &dsv);

    // UI는 장면 위에 마지막으로 그린다. 백엔드는 자기 PSO, 루트 시그니처,
    // 테이블을 묶으므로 이 뒤에 장면을 더 그리려면 엔진 것을 다시 묶어야 한다.
    // 힙은 위에서 묶은 m_srvHeap을 그대로 쓴다.
    ImGui_ImplDX12_RenderDrawData(ImGui::GetDrawData(), m_commandList.Get());
    RecordTimestamp(TimedPass::Gui, Timestamp::End);

    // ---- 프레임 끝: 자원을 프레임 경계의 상태로 되돌린다 ----
    Transition(backBuffer, D3D12_RESOURCE_STATE_RENDER_TARGET,
               D3D12_RESOURCE_STATE_PRESENT);

    // 그림자 맵을 다음 프레임이 시작할 상태(DEPTH_WRITE)로 되돌린다. 상태는
    // 커맨드 리스트를 넘어 이어지므로, 이 리스트가 끝날 때의 상태가 다음
    // 리스트의 출발 상태다. 배리어도 리스트에 기록하는 명령이라 Close() 전에
    // 둔다. 위 백버퍼 배리어가 같은 일을 백버퍼에 한다.
    //
    // 이 배리어를 빼면 두 번째 프레임부터 기본 디버그 레이어가 "배리어의
    // before 상태가 자원의 실제 상태와 다르다"는 오류를 낸다. 반대로 두
    // 배리어를 모두 빼면 기본 디버그 레이어는 조용하다. 디스크립터 테이블로
    // 읽는 자원의 상태는 GPU 기반 검증(kEnableGpuBasedValidation)만 잡는다
    // (Incompatible texture barrier layout).
    Transition(m_shadowMap.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
               D3D12_RESOURCE_STATE_DEPTH_WRITE);

    const UINT firstQuery = m_frameIndex * kTimestampsPerFrame;
    m_commandList->ResolveQueryData(
        m_timestampHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, firstQuery,
        kTimestampsPerFrame, frame.timestampReadback.Get(), 0);
    Check(m_commandList->Close(), "Close");

    ID3D12CommandList *commandLists[] = {m_commandList.Get()};
    m_commandQueue->ExecuteCommandLists(1, commandLists);

    Check(m_swapChain->Present(1, 0), "Present");

    // 이 프레임을 제출한 번호를 기억해 두고, 기다리지 않고 넘어간다.
    frame.fenceValue = Signal();
    frame.hasTimestampSubmission = true;
    m_backBufferIndex = m_swapChain->GetCurrentBackBufferIndex();
    m_frameIndex = (m_frameIndex + 1) % kFrameCount;
}

void Engine::DrawScene(FrameResource &frame, const Scene &scene,
                       const std::vector<UINT> *tables,
                       const XMMATRIX *placement) {
    for (std::size_t i = 0; i < scene.items.size(); ++i) {
        const SceneItem &item = scene.items[i];
        if (tables) {
            m_commandList->SetGraphicsRootDescriptorTable(
                kRootMaterialTextures, SrvGpuHandle((*tables)[i]));
        }
        const Mesh &mesh = scene.meshes[item.meshIndex];
        XMMATRIX world = XMLoadFloat4x4(&item.world);
        // glTF 부품별 변환을 유지한 채 모델 전체를 배치한다.
        if (placement)
            world = world * (*placement);
        DrawMesh(frame, mesh, MakeMeshConstants(world, item.material));
    }
}

void Engine::DrawMesh(FrameResource &frame, const Mesh &mesh,
                      const MeshConstants &constants) {
    // 상수를 버퍼에 쓰는 일은 프레임 자원이, 그 주소를 b0에 연결하는 일은 루트
    // 시그니처를 가진 엔진이, 그리기는 메시가 한다.
    const D3D12_GPU_VIRTUAL_ADDRESS address =
        frame.WriteConstants(&constants, sizeof(constants));
    m_commandList->SetGraphicsRootConstantBufferView(kRootMeshConstants,
                                                     address);
    mesh.Draw(m_commandList.Get());
}

// 지금까지 제출한 모든 작업 뒤에 펜스 쓰기를 큐에 넣고, GPU가 거기에 도달했을
// 때 펜스가 갖게 될 값을 돌려준다.
UINT64 Engine::Signal() {
    const UINT64 value = ++m_fenceCounter;
    Check(m_commandQueue->Signal(m_fence.Get(), value), "Signal");
    return value;
}

void Engine::WaitForFenceValue(UINT64 value) {
    if (m_fence->GetCompletedValue() >= value)
        return;

    Check(m_fence->SetEventOnCompletion(value, m_fenceEvent),
          "SetEventOnCompletion");
    WaitForSingleObject(m_fenceEvent, INFINITE);
}

// 지금까지 제출한 모든 작업을 GPU가 끝낼 때까지 기다린다.
void Engine::WaitForGpu() { WaitForFenceValue(Signal()); }

void Engine::DeferRelease(ComPtr<ID3D12Resource> resource, UINT64 fenceValue) {
    // ReleaseCompletedResources()는 첫 미완료 항목에서 멈추므로 펜스 값이
    // 넣는 순서대로 줄지 않아야 한다. 더 작은 값이 뒤에 오면 앞 항목에 막혀
    // 늦게 놓인다.
    assert(m_pendingReleases.empty() ||
           m_pendingReleases.back().fenceValue <= fenceValue);
    m_pendingReleases.push_back({fenceValue, std::move(resource)});
}

// 펜스 값은 넣은 순서대로 커지므로 큐 앞에서부터 보고, 처음 만나는 미완료
// 항목에서 멈춘다. 항목을 꺼내면 ComPtr이 참조를 놓는다.
void Engine::ReleaseCompletedResources() {
    // GPU가 지금까지 지나간 가장 큰 펜스 값이다. 기다리지 않고 바로 읽는다.
    const UINT64 completedValue = m_fence->GetCompletedValue();

    while (!m_pendingReleases.empty() &&
           m_pendingReleases.front().fenceValue <= completedValue)
        m_pendingReleases.pop_front();
}
