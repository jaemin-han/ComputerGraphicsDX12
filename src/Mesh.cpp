#include "Mesh.h"

#include "Util.h"

#include <iterator>
#include <utility>

using Microsoft::WRL::ComPtr;

namespace {

// 기본 힙에 size바이트 버퍼를 만들고, data를 스테이징 업로드 버퍼에 담아
// 기본 힙으로 복사하는 명령을 기록한다. 복사 뒤 상태 전환은 호출자가 한다.
ComPtr<ID3D12Resource>
CreateDefaultBuffer(ID3D12Device *device,
                    ID3D12GraphicsCommandList *commandList, const void *data,
                    UINT64 size,
                    std::vector<ComPtr<ID3D12Resource>> &uploadBuffers) {
    D3D12_HEAP_PROPERTIES heap = {};
    heap.Type = D3D12_HEAP_TYPE_DEFAULT;

    D3D12_RESOURCE_DESC desc = {};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width = size;
    desc.Height = 1;
    desc.DepthOrArraySize = 1;
    desc.MipLevels = 1;
    desc.SampleDesc.Count = 1;
    desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

    // 기본 힙 버퍼는 넘긴 값과 상관없이 COMMON으로 만들어지므로 COMMON을
    // 넘긴다. 아래 복사 명령이 쓰는 순간 COPY_DEST로 암묵 승격된다.
    ComPtr<ID3D12Resource> buffer;
    Check(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                                          D3D12_RESOURCE_STATE_COMMON,
                                          nullptr, IID_PPV_ARGS(&buffer)),
          "CreateCommittedResource");

    // 스테이징 버퍼는 업로드 힙이라 GENERIC_READ에 고정이다. GENERIC_READ에
    // COPY_SOURCE 비트가 들어 있어 복사 원본으로 쓸 때 전환하지 않는다.
    ComPtr<ID3D12Resource> upload = CreateUploadBuffer(device, size);
    CopyToBuffer(upload.Get(), data, static_cast<size_t>(size));

    // 기록만 한다. 실제 복사는 커맨드 리스트를 실행할 때 GPU가 한다.
    commandList->CopyBufferRegion(buffer.Get(), 0, upload.Get(), 0, size);

    // 이 함수가 돌아올 때 GPU는 아직 복사하지 않았다. 업로드 버퍼의 수명을
    // 호출자에게 넘긴다.
    uploadBuffers.push_back(std::move(upload));
    return buffer;
}

D3D12_RESOURCE_BARRIER TransitionBarrier(ID3D12Resource *resource,
                                         D3D12_RESOURCE_STATES before,
                                         D3D12_RESOURCE_STATES after) {
    D3D12_RESOURCE_BARRIER barrier = {};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = resource;
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barrier.Transition.StateBefore = before;
    barrier.Transition.StateAfter = after;
    return barrier;
}

} // namespace

Mesh Mesh::Create(ID3D12Device *device, ID3D12GraphicsCommandList *commandList,
                  const MeshData &data,
                  std::vector<ComPtr<ID3D12Resource>> &uploadBuffers) {
    const UINT vertexBytes =
        static_cast<UINT>(sizeof(Vertex) * data.vertices.size());
    const UINT indexBytes =
        static_cast<UINT>(sizeof(uint32_t) * data.indices.size());

    // 정점 버퍼와 인덱스 버퍼는 같은 방식으로 기본 힙에 올린다. 차이는 복사
    // 뒤 상태와 뷰가 알려 주는 해석뿐이다.
    Mesh mesh;
    mesh.m_vertexBuffer = CreateDefaultBuffer(
        device, commandList, data.vertices.data(), vertexBytes, uploadBuffers);
    mesh.m_indexBuffer = CreateDefaultBuffer(
        device, commandList, data.indices.data(), indexBytes, uploadBuffers);

    // 복사가 끝나면 입력 조립기(IA)가 읽을 상태로 바꾼다. 암묵 승격은
    // COMMON에서만 되므로 COPY_DEST에서는 배리어로 바꾼다. 버퍼는 GPU가 그
    // 제출(ExecuteCommandLists)을 끝내면 COMMON으로 돌아가(decay) 다음
    // 드로우에서 다시 승격되지만, 업로드와 드로우를 한 커맨드 리스트에 기록할
    // 때도 맞도록 남긴다. 두 전환을 한 번에 기록한다.
    const D3D12_RESOURCE_BARRIER barriers[] = {
        TransitionBarrier(mesh.m_vertexBuffer.Get(),
                          D3D12_RESOURCE_STATE_COPY_DEST,
                          D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER),
        TransitionBarrier(mesh.m_indexBuffer.Get(),
                          D3D12_RESOURCE_STATE_COPY_DEST,
                          D3D12_RESOURCE_STATE_INDEX_BUFFER),
    };
    commandList->ResourceBarrier(static_cast<UINT>(std::size(barriers)),
                                 barriers);

    // 정점 버퍼는 정점 하나의 크기(Stride)로 잘라 읽는다.
    mesh.m_vertexBufferView.BufferLocation =
        mesh.m_vertexBuffer->GetGPUVirtualAddress();
    mesh.m_vertexBufferView.StrideInBytes = sizeof(Vertex);
    mesh.m_vertexBufferView.SizeInBytes = vertexBytes;

    // 인덱스 버퍼는 형식(32비트 정수)으로 읽는다.
    mesh.m_indexBufferView.BufferLocation =
        mesh.m_indexBuffer->GetGPUVirtualAddress();
    mesh.m_indexBufferView.Format = DXGI_FORMAT_R32_UINT;
    mesh.m_indexBufferView.SizeInBytes = indexBytes;

    mesh.m_indexCount = static_cast<UINT>(data.indices.size());
    return mesh;
}

void Mesh::Draw(ID3D12GraphicsCommandList *commandList) const {
    commandList->IASetVertexBuffers(0, 1, &m_vertexBufferView);
    commandList->IASetIndexBuffer(&m_indexBufferView);
    commandList->DrawIndexedInstanced(m_indexCount, 1, 0, 0, 0);
}
