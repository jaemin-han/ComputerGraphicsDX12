# DX12 실험 및 확장 아이디어 백로그

개발 도중 떠오르는 기술 실험과 하고 싶은 기능 아이디어를 한곳에 모아 관리하는 문서다. 새 파일로 쪼개지 않고 이 문서에 섹션을 추가한다. 1차 포트폴리오 동결 전까지는 아이디어만 기록하고, 동결 이후 [학습 로드맵](../../StudyAndJob/study/roadmap.md) 4단계에서 한 번에 하나씩 골라 구현한다.

---

## 1. Height Mapping + 적응형 LOD 비교 실험 (4단계 1순위 후보)

DX11 Height Mapping 실습(`ComputerGraphicsDX11_Part3` 11 Step3)에서 확인한 **정점 밀도 의존성**과 **CPU 고밀도 분할의 비효율**을 DX12에서 적응형 테셀레이션 등으로 해결·비교하는 실험이다.

### 구현·비교할 방식

1. **기준선 — CPU 고밀도 격자 + VS Displacement**
   - CPU에서 높은 분할 수로 격자 정점·인덱스 버퍼를 생성해 올리고, VS에서 `SampleLevel(..., 0).r` → `[-1, 1]` 복원(`height * 2 - 1`) → `normalWorld * heightScale` 변위 수행.
   - 정점 메모리·VS 부하와 카메라 원거리 영역까지 불필요하게 쪼개지는 낭비를 기준선으로 측정.
2. **Tessellation 파이프라인 + DS Displacement (`VS → HS → Tessellator → DS`)**
   - 하드웨어 `maxtessfactor` 상한(`64`) 때문에 CPU가 굵직한 쿼드 패치 격자를 공급하고 GPU가 패치 내부를 세분화하는 2단 구조 구성.
   - **역할 분리**: VS는 제어점 속성만 전달하고, DS에서 보간 후 Height Map 샘플링·변위·투영 수행(GS 불필요).
   - **LOD 기준과 크랙 방지**: 거리 상수 하드코딩 대신 패치 각 변의 양 끝점을 화면 공간으로 투영한 픽셀 길이를 목표 삼각형 크기로 나누어 팩터 계산. 인접 패치 경계 틈(Crack / T-junction)을 막기 위해 `edges[0..3]` 는 공유 변 기준으로 대칭 계산해 분할 수를 일치시킴.
3. **(대조군, 선택) Parallax Occlusion Mapping (PS)**
   - 정점 4개 사각형에서 PS 탄젠트 공간 레이 마칭으로 내부 시차만 표현하고, **외곽 실루엣이 평평하게 남는 한계**를 정점 변위 방식과 대조.
4. **(후속 분리) Mesh Shader (`AS → MS`) 및 SSAO**
   - `DXC` 및 `SM 6.5` 전환이 필요한 Mesh Shader와 실시간 SSAO는 1차 비교 실험 범위에서 분리해 별도 후속 과제로 다룬다.

### 구현 시 챙길 포인트

1. **매크로 법선 재계산**: `heightScale` 이 커지면 기본 평면 법선만으로는 조명이 어긋나므로, DS 또는 PS에서 하이트맵 중앙 차분 등으로 매크로 법선을 재계산한다.
2. **비픽셀 셰이더 자원 상태**: VS·DS에서 하이트맵을 읽으려면 루트 가시성과 리소스 배리어(`NON_PIXEL_SHADER_RESOURCE`)를 맞춰야 한다.
3. **그림자 패스 정합성**: 그림자를 켠 비교에서는 그림자 패스에도 같은 변위·분할 기준을 적용할지 명시해 자기 그림자 어긋남을 막는다.
4. **팩터 안정성**: 근평면(`near`) 근처나 카메라 뒤를 걸치는 에지의 화면 투영 폭주를 막기 위해 경계 구 지름이나 클리핑·상한을 둔다.
5. **정량 계측**: 패스별 GPU 타임스탬프와 함께 `D3D12_QUERY_TYPE_PIPELINE_STATISTICS`(프리미티브 수, HS·DS·PS 호출 수, 미세 삼각형에 의한 Quad Overdraw 경향) 및 `integer` 대 `fractional_*` 파티셔닝 팝핑 차이를 확인한다.

---

## 2. Mipmap 샘플링 방식 비교 실험 (3단계 밉맵 도입 직후 경량 후보)

DX11 밉맵 실습(`ComputerGraphicsDX11_Part3` 11 Step1)에서 관찰한 **등방성 블러 대 에일리어싱 트레이드오프**를 DX12에서 비교하는 경량 실험이다.

### 비교할 3가지 방식

1. **기본 등방성 Linear (`D3D12_FILTER_MIN_MAG_MIP_LINEAR`, `Sample`)**: `max(|dx|, |dy|)` 기준 레벨 선택. 에일리어싱 억제에 강하지만 비스듬한 바닥에서 과하게 뭉개짐.
2. **수동 로그 공간 산술평균 LOD (`ddx` / `ddy` + `SampleLevel`)**: `0.5 * (log2|dx| + log2|dy|)` 로 직접 계산해 중간 거리 선명도와 지평선 잔여 에일리어싱 확인.
3. **비등방성 필터링 (`D3D12_FILTER_ANISOTROPIC`, `MaxAnisotropy` 1/4/8/16)**: 짧은 축 기준으로 레벨을 고르고 긴 축으로 다중 샘플링해 블러와 지직거림(Temporal Aliasing)을 함께 잡는지 비교.

---

## 3. 평면 거울 반사 + 반사 클리핑 비교 실험 (후속 후보)

DX11 스텐실 거울 실습(`ComputerGraphicsDX11_Part3` 13 Step1~2)에서 확인한 **스텐실은 화면상 거울 영역만 제한할 뿐 거울 뒤 물체가 반사되어 앞쪽에 비치는 문제는 막지 못한다**는 한계를 해결하는 실험이다.

### 구현·비교할 방식

1. **기준선 — 스텐실 거울 4패스**: `D24_UNORM_S8_UINT`(또는 `D32_FLOAT_S8X24_UINT`), `OMSetStencilRef` / `OMSetBlendFactor` 동적 상태, 일반·반사 `b1` 두 벌 선형 할당(`eyeWorld` 반사 및 4패스 실제 카메라 복귀 주의), 반사 PSO `FrontCounterClockwise = TRUE`, 반사 직전 depth-only clear.
2. **Clip plane (`SV_ClipDistance0` 대 PS `clip()`)**: 거울 평면 부호 거리로 거울 뒤 물체를 하드웨어 클리핑하는 방식과 PS `clip()` 의 PS 호출·비용 차이 PIX 비교.
3. **Oblique near plane (Lengyel 기법)**: 셰이더 수정 없이 반사 투영 행렬의 near 평면을 거울 평면에 맞추되, far 평면 왜곡에 따른 원거리 z-fighting 발생 여부 확인.
4. **(선택 대조) Render-to-texture 평면 반사**: 추가 RT 비용 및 거칠기·노멀 왜곡 활용성 비교.
