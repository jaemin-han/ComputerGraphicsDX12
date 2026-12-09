# 포트폴리오 재료

포트폴리오(PDF 6~10쪽, 2분 안팎 영상)를 쓸 때 꺼내 쓸 재료를 기능이 끝날 때마다 모은다. 완성된 글이 아니라 근거 목록이다. 초기 목차는 11월 계획(`StudyAndJob/study/archive/part3-dx12-internship-plan.md`)의 `포트폴리오` 절에서 출발했다.

- 기능을 끝내고 커밋할 때 이 파일의 `기능별 기록` 에 한 항목을 더하고, 화면이 바뀌었으면 캡처를 `images/` 에 `날짜-내용.png` 로 둔다.
- 설계 판단은 "고른 안, 버린 안, 이유"로 적는다. 사용자가 처음에 틀렸다가 바로잡은 판단도 적는다. 학습 과정과 디버깅 사례의 재료가 된다.
- 강의 코드, 실습 정답, Part 2 Shadertoy 파생 코드는 넣지 않는다. 레이 씬 화면과 코드는 Shadertoy 원본(`fsGcW3`)의 이용 조건을 확인한 뒤 넣을지 정한다.
- 이전 직장의 내부 경로, 고객명, 코드, 비공개 수치는 넣지 않는다.

## 절별 후보

목차 번호는 계획 문서와 같다. 각 줄은 아래 `기능별 기록` 이나 `DEVELOPMENT.md`(11/21 전에는 README)의 해당 항목을 가리킨다.

1. **만든 것과 범위, 하지 않은 것**
   - 만든 것(11/16 기준): 프레임 2개 동시 진행, 상수 선형 할당, 디스크립터 테이블, 텍스처 업로드, 스카이 패스와 패스별 PSO, 깊이 버퍼, ImGui, 쿼터니언 1인칭 카메라, 재질 구 격자.
   - 하지 않은 것: 리사이즈(고정 창), HDR과 톤 매핑, IBL, 밉맵, 노멀 매핑, 렌더 그래프, 바인드리스, DXC.
2. **패스별 입출력과 배리어**
   - 백버퍼 PRESENT ↔ RENDER_TARGET, 텍스처 COPY_DEST → PIXEL_SHADER_RESOURCE. 깊이 버퍼는 DEPTH_WRITE 고정이라 배리어가 없다(그림자 맵에서 DSV ↔ SRV 전환이 생긴다).
   - 하늘(깊이 끔) → 메시(깊이 테스트) → ImGui(자기 PSO, 루트 시그니처) 순서.
   - 메시 버퍼는 `COMMON` 으로 만들어 복사 때 `COPY_DEST` 로 암묵 승격되고, 배리어로 IA 읽기 상태가 된 뒤 제출이 끝나면 `COMMON` 으로 decay한다. 텍스처는 decay하지 않아 배리어로 정한 상태가 프레임을 넘어 남는다. (12/09, 아래 기록)
   - 그림 후보: 깊이 버퍼 전후(`images/2026-11-13-no-depth-buffer.png` → `images/2026-11-13-depth-buffer.png`), 스카이 패스(`images/2026-11-14-sky-pass.png`).
3. **프레임 자원, 펜스의 수명 관리**
   - 같은 칸을 쓴 두 프레임 전의 펜스 값만 기다리고, 끝의 `Signal` 은 다음 대기의 짝이다. 임시 계측으로 324프레임 중 320프레임에서 2개가 진행 중이었다(11/13).
   - 자원별 개수 기준: CPU가 쓰고 GPU가 나중에 읽는 것만 프레임별(할당자, 상수 버퍼), 나머지는 하나(리스트, 큐, 펜스, 깊이 버퍼, SRV 칸). Notion `Ray Scene` 의 표.
   - 리소스, 뷰(디스크립터), 디스크립터 칸의 수명이 따로 움직인다. 디스크립터는 리소스를 붙잡지 않는다(DX11 SRV는 AddRef).
   - 리사이즈를 하지 않았으므로 고정 창이라는 한계를 적는다.
   - 초기화 업로드를 0번 칸의 프레임처럼 펜스 값 1로 표시하고 업로드 버퍼를 지연 해제 큐에 넘겨 `WaitForGpu()` 를 없앴다. (12/09, 아래 기록)
4. **설계 판단 3건 후보** (고를 때 깊게 구역에 속하는 것을 우선한다)
   - 상수 선형 할당: "i번 드로우 = 256B i번 칸" → "지금까지 쓴 바이트 수로 다음 위치". 크기가 다른 b1(336B)이 섞였기 때문이다. (11/14, `de3df4c`)
   - 텍스처 SRV를 프레임별로 나누지 않는다: 초기화 때 한 번 쓰고 읽기만 하므로. 같은 칸을 드로우마다 다시 쓰는 구조라면 상수처럼 진행 중인 프레임이 읽는 칸을 덮어쓴다. (11/14, `8bf329f`)
   - 깊이 버퍼는 엔진에 하나: GPU만 읽고 쓰고 프레임은 한 큐에서 차례로 실행된다. CPU가 쓰고 GPU가 나중에 읽는 상수 버퍼와 다른 점이다. (11/13, `b34e16e`)
   - 카메라 방향을 각도로 저장하고 회전은 쿼터니언으로 만든다. (11/16, `464a274`, 아래 기록)
   - 재질을 b0에 직접 둔다. (11/16, `7a32897`, 아래 기록)
5. **측정 실험 후보** — 11/19 그림자 맵 해상도별 PIX 재생 시간과 화질 비교.
6. **디버깅 사례 1~2건 후보**
   - 업로드 버퍼를 `WaitForGpu()` 전에 놓으면 디버그 레이어가 `CORRUPTION ... referenced by GPU operations in-flight` 를 내고, Release에서는 멀쩡해 보인다. (11/13, `925f889`)
   - 텍스처 배리어를 빼면 기본 디버그 레이어는 조용하고 GPU 기반 검증만 `Incompatible texture barrier layout` 을 낸다. 디스크립터 테이블로 읽는 리소스의 상태는 드로우 때 검사되지 않기 때문이다. (11/14, `8bf329f`)
   - ImGui 1.92 DX12 백엔드에서 `RendererHasTextures` 를 끄면 폰트 아틀라스가 만들어지지 않아 assert로 멈춘다. 칸 하나를 지키는 조건은 할당 콜백에서 예외로 지켰다. (11/16, `98319f7`)
   - VS 2026 그래픽 진단은 이 PC에서 D3D12 재생이 `E_NOINTERFACE` 로 실패해 RenderDoc으로 셰이더를 디버깅했다. (11/15)
   - 드로우 세 개가 같은 상수 칸을 쓰면 마지막 값만 그려지고 디버그 레이어는 조용하다. 잘못된 값은 API 오류가 아니다. (11/13, `ea08135`)
   - `Present` 를 `ExecuteCommandLists` 앞으로 옮기면 디바이스가 제거된다. RT → PRESENT 배리어를 빼면 화면은 멀쩡하지만 디버그 레이어가 오류를 낸다. (11/12, Hello Triangle)
   - `DEFAULT` 버퍼를 `COPY_DEST` 로 만들면 디버그 레이어가 "버퍼는 사실상 `COMMON` 으로 만들어진다"는 경고를 내는데, 복사와 그 뒤 배리어는 오류 없이 통과한다. 원인은 암묵 승격이었다. (12/09)
7. **이전 직장의 C++·GPU 경험**: 사용자가 쓴다.
8. **작업 방식과 다음 계획**
   - 구조와 핵심 판단은 사용자가, 세부 구현과 통합은 코딩 에이전트가 맡았다. 11/17부터는 핵심 로직을 `TODO(학습):` 로 비운 틀을 사용자가 채운다.
   - 판단마다 코드 없이 설명하고 에이전트 질문으로 확인했다(예: 11/16 판단 1 재확인).

## 기능별 기록

11/12~11/15 항목은 11/16에 README, 커밋 메시지, Notion `DX12 학습` 의 `Hello Triangle`, `Ray Scene` 페이지에서 옮겨 적었다. 캡처는 그때 Notion에 올린 것이다. 레이 PS 단계와 Part 2 비교 캡처(Notion `Ray Scene` 의 06~14번)는 Shadertoy 파생 장면이고 Part 2 실행 화면을 포함해 이 저장소에 두지 않는다. 필요하면 Notion에서 받는다.

### 11/12 Hello Triangle 흐름 학습 (`7385e0c`, 코드는 `02ad1f1` 에이전트 구현)

- 코드 없이 한 프레임을 설명하는 확인까지 마쳤다. 정리는 Notion `Hello Triangle` 페이지에 있다.
- 실험(디버깅 사례 후보):
  - RT → PRESENT 배리어를 지우면 화면은 멀쩡한데 디버그 레이어가 `[D3D12 ERROR]` 를 낸다. 삼각형 하나라 GPU가 금방 끝났고 두 상태의 메모리 형식이 같을 수 있어 우연히 맞게 나왔다. "화면이 멀쩡하다고 맞는 코드가 아니다."
  - `Present` 를 `ExecuteCommandLists` 앞으로 옮기면 큐 순서가 [화면 전환][그리기]가 되어 "current back buffer" 오류 뒤 디바이스가 제거된다(`DXGI_ERROR_ACCESS_DENIED`, 이후 `0x887A0005`).
  - 뷰포트는 좌표 변환, 시저는 자르기다. 시저만 줄이면 삼각형이 잘리지만 `ClearRenderTargetView` 는 시저의 영향을 받지 않는다.
- 정리한 구분: 기록할 때 읽는 것(RTV 칸 내용, 정점 버퍼 view)과 실행할 때 읽는 것(할당자 메모리, 정점·상수 데이터, 셰이더가 읽는 디스크립터). 11/16 판단 1 재확인의 "복사냐 참조냐"가 여기서 이어진다.

### 11/13 프레임 2개 동시 진행 (`530affe`)

- 고른 안: 할당자와 "그 프레임이 기다릴 펜스 값"은 프레임별, 큐, 리스트, 펜스, 이벤트, 카운터는 앱 전체에 하나. 매 프레임 끝의 `WaitForGpu()` 를 없애고 시작할 때 자기 칸의 펜스 값까지만 기다린다.
- 이유: 리스트는 명령을 할당자에 쓰므로 제출 직후 다른 할당자로 `Reset` 할 수 있다. 펜스는 계속 커지는 숫자라 하나로 모든 프레임을 구분한다.
- 측정(임시 계측): `Render()` 시작 때 미완료 프레임 수를 세었더니 324프레임 중 320프레임에서 2개, 3개 이상은 없었다. vsync에 묶여 CPU가 GPU보다 2프레임 앞서다가 자기 칸에서 기다린다. 포트폴리오 3절 근거로 쓸 수 있다.
- 자원별 개수 표("CPU가 쓰고 GPU가 나중에 읽는 것만 프레임별")는 Notion `Ray Scene` 의 `자원을 몇 벌 둘까` 에 있다. 3절에 그대로 쓸 만하다.

### 11/13 엔진과 메시 분리 (`018fc48`, `a3293ad`)

- 처음 결정: 엔진이 메시를 갖고 만들고 그린다, 메시는 데이터만. 싱글톤은 쓰지 않는다(`main()` 에서 하나).
- 바꾼 결정: `Engine.cpp` 가 길어져 나눴다. 기준은 함수가 필요로 하는 객체와 다루는 데이터의 수명이다. `Mesh` 는 앱 수명 버퍼와 `Create`/`Draw`, `FrameResource` 는 상수 칸에 쓰기, `Engine` 은 그 주소를 몇 번 루트 파라미터에 묶을지(바인딩).
- 드로우별 상수가 메시에 없는 이유: 같은 메시를 여러 번 그리면 값이 다르다. 상수는 메시가 아니라 드로우에 속한다.

### 11/13 드로우별 상수 b0 (`ea08135`, `1630807`)

- 화면: `images/2026-11-13-per-draw-constants.png` (같은 삼각형을 b0만 바꿔 세 번)
- 고른 안: 프레임마다 업로드 버퍼 하나를 256B 칸으로 나눠 i번 드로우는 i번 칸(이후 선형 할당으로 바뀜). b0은 루트 CBV.
- 버린 안: 디스크립터 테이블로 CBV를 넘기기. 드로우마다 view를 만들고 그 칸의 수명까지 관리해야 한다.
- 실험(디버깅 사례 후보): 세 드로우가 모두 0번 칸을 쓰게 하면 마지막 위치에 삼각형 하나만 보이고 디버그 레이어는 조용하다. 잘못된 값은 API 사용 오류가 아니라 검증이 잡지 못한다.
- DX11 대비: `Map(WRITE_DISCARD)` 때 드라이버가 몰래 새 메모리를 주던 일을 앱이 맡는다.

### 11/13 깊이 버퍼 (`b28f228` → `b34e16e`)

- 화면: `images/2026-11-13-no-depth-buffer.png` (마지막에 그린 바닥이 구를 덮음) → `images/2026-11-13-depth-buffer.png`. 비교하려고 일부러 단계를 나눴다. 포트폴리오 2절의 전후 비교 그림 후보다.
- 고른 안: 깊이 버퍼는 엔진에 하나. 버린 안: 프레임별 두 벌. 이유: GPU만 읽고 쓰고 프레임들은 한 큐에서 차례로 실행된다.
- `DEPTH_WRITE` 상태로 만들어 그대로 두므로 배리어가 없다. 그림자 맵에서 DSV ↔ SRV 전환이 생긴다.

### 11/13 텍스처 업로드 (`328e0fd`, `925f889`)

- 고른 안: DirectXTex(CPU 이미지까지만). 버린 안: DirectXTK12 `ResourceUploadBatch`(업로드, 복사, 상태 전환을 숨김). 이유: 업로드 버퍼, `CopyTextureRegion`, 배리어, 완료 대기를 직접 다루려고. 사용자가 골랐다.
- 순서: `COPY_DEST` 로 생성 → 업로드 버퍼에 줄 간격(256B 정렬) 맞춰 memcpy → `CopyTextureRegion` → 배리어 `COPY_DEST → PIXEL_SHADER_RESOURCE` → 제출 → 펜스 대기 → 업로드 버퍼 해제.
- 실험(디버깅 사례 1순위 후보): `WaitForGpu()` 전에 업로드 버퍼를 놓으면 Debug에서 `CORRUPTION: ... referenced by GPU operations in-flight` 로 멈추고, Release에서는 겉보기에 멀쩡하다. 타이밍에 따라 가끔만 드러나는 버그다. DX11에서는 런타임이 스테이징 텍스처를 살려 두었다(Part 3 `D3D11Utils.cpp`).
- 텍스처는 CC0(Poly Haven) 자산이라 포트폴리오에 써도 된다(`assets/README.md`).

### 11/14 디스크립터 테이블 (`8bf329f`)

- 화면: `images/2026-11-14-descriptor-table.png` (확인용 PS가 모든 메시에 t3을 입힘)
- 고른 안 1: SRV 칸은 초기화 때 한 번 쓰고 읽기만 하므로 프레임별로 나누지 않는다. 고른 안 2: t1~t3 연속 3칸을 테이블 하나로, 프레임마다 한 번 설정. 샘플러는 정적 샘플러.
- 버린 안: 메시별 테이블. 모든 드로우가 같은 세 장을 쓴다(메시마다 텍스처가 다르면 공유 테이블과 메시별 테이블로 나눈다).
- 실험(디버깅 사례 후보): 업로드 배리어를 빼면 기본 디버그 레이어는 조용하고 화면도 정상처럼 보인다. GPU 기반 검증을 켜야 `Incompatible texture barrier layout` 이 난다. 테이블로 읽는 리소스의 상태는 CPU 쪽 검증이 추적하지 못한다.

### 11/14 스카이 패스와 두 번째 PSO (`806e15b`)

- 화면: `images/2026-11-14-sky-pass.png`
- 고른 안: 하늘을 맨 먼저 깊이 테스트와 쓰기 없이 그린다(Part 2 방식). 앞면을 버려(`CULL_MODE_FRONT`) 같은 구 메시를 안쪽에서 본다.
- 버린 안: 트랙볼 예제처럼 마지막에 깊이 테스트로 그리기. 가려진 픽셀의 PS를 아끼지만 반지름 10 하늘 구가 12 넘게 떨어진 바닥 모서리를 가린다.
- PSO는 만든 뒤 바꿀 수 없으므로 깊이 상태와 컬링이 다른 패스는 PSO를 따로 둔다(계획의 "패스별 PSO").

### 11/14 상수 선형 할당 (`de3df4c`)

- 고른 안: 지금까지 쓴 바이트 수로 다음 위치를 정하고 256B 배수로 올림한다. 오프셋은 버퍼의 사용량이라 `FrameResource` 에 두고 그 프레임의 펜스 대기 뒤에만 0으로 되돌린다.
- 버린 안: "i번 드로우 = 256B i번 칸". 크기가 다른 b1(336B)이 섞이면 칸 번호로 위치를 셀 수 없다.
- 버퍼가 엔진에 하나뿐이었다면 0으로 되돌리는 순간 GPU가 읽고 있는 이전 프레임의 상수를 덮어쓴다. DirectXTK12 `GraphicsMemory`, MiniEngine `LinearAllocator` 와 같은 구조다.

### 11/14~11/15 레이 PS 0~4단계와 Part 2 비교 (`8d63778` ~ `4d35004`)

- 화면: Notion `Ray Scene` 06~14번(저장소에 두지 않음). 레이 씬이 돌아가는 코드는 로컬 태그 `ray-scene`.
- 포트폴리오에서는 DX12 베이스를 설명하는 보조 자료다. Shadertoy 원본 `fsGcW3` 의 이용 조건을 확인하기 전까지 코드와 화면을 제출물에 넣지 않는다. Part 2 비교 캡처는 강의 실행 화면을 포함하므로 넣지 않는다.
- 설계로 쓸 수 있는 것(장면 무관): "프레임별 b1 + 물체별 b0" 구조, 래스터가 1차 광선을 대신하고 PS가 2차 광선만 추적, 재귀 대신 weight를 미리 곱한 광선 스택(깊이 우선이라 `MaxRayDepth + 1` 칸이면 충분).
- 확인 질문 기록: weight 0.032(유리 0.04 → 거울 0.8), 스택 크기 이유, `objectIndex = 0` 이면 바닥 픽셀이 한 점으로 모임.

### 11/16 ImGui (`98319f7`)

- 화면: `images/2026-11-16-imgui-overlay.png`
- 판단: 셰이더 가시 힙을 4칸으로 늘리고 폰트 SRV를 3번 칸에 둔다. 0~2번(t1~t3)은 그대로라 테이블 설정이 바뀌지 않는다.
- 백엔드는 `SetDescriptorHeaps` 를 하지 않고 자기 PSO, 루트 시그니처를 묶으므로 맨 마지막에 그린다.

### 11/16 판단 1 재확인 (코드 없음)

- 바로잡은 것: 배리어는 메모리 상태라 리소스를, Clear와 OMSet은 해석이 필요해 뷰를 받는다. 디스크립터 테이블은 칸의 위치를 기록해 GPU가 실행 때 읽고(참조), OMSet과 Clear는 호출 때 내용을 복사한다. 이유는 크기(최대 8+1칸 대 수천 칸)와 소비자(고정 기능 대 셰이더)다. 루트 시그니처는 "복사되는 층"이라 64 DWORD 한도가 있다.
- 처음 틀린 답: "SRV는 초기화 때 한 번이면 끝"(힙에 쓰기와 커맨드 리스트에 묶기를 섞음), "직전 프레임을 기다린다"(실제로는 두 프레임 전).

### 11/16 1인칭 카메라 (`464a274`)

- 화면: `images/2026-11-16-camera-quaternion-t0.png` 와 `images/2026-11-16-camera-orbit-lookat-t0.png` 가 같다. 쿼터니언으로 만든 뷰 `T(−p)·R(conj(q))` 가 기존 `XMMatrixLookAtLH` 와 같은 행렬이라는 근거다. `images/2026-11-16-camera-yaw-34deg.png` 는 커서 200픽셀 이동으로 yaw 34.4°(200 × 0.003 rad), 지평선은 수평이다.
- 고른 안: yaw, pitch 두 각도로 저장하고 매 프레임 쿼터니언으로 회전을 만든다.
- 버린 안: 카메라 자기 축으로 쿼터니언을 누적(트랙볼 방식). 원을 그리면 회전이 교환되지 않아 시선 축 회전(roll)이 쌓여 지평선이 기운다. 고쳐도 pitch 제한에 각도가 필요하다. 행렬만 쓰는 방식(9.1)은 화면이 같지만 쿼터니언을 직접 써 보려고 택하지 않았다.
- 이유: FPS 카메라는 roll이 없다(언리얼 에디터 뷰포트, `FRotator` 와 같은 구조).
- 학습: 단위 쿼터니언의 역회전은 켤레다. 처음에는 축별 쿼터니언을 반대 각도로 다시 만들자고 답했다(조각과 역순을 알아야 함).

### 11/16 재질 구 격자 (`7a32897`)

- 화면: `images/2026-11-16-sphere-grid.png` (PBR 전 임시 셰이딩)
- 고른 안: 2줄 × 5개(앞줄 비금속, 뒷줄 금속, 가로 roughness 0 → 1)를 바닥에 닿게 놓는다.
- 버린 안: 5×5 metallic × roughness 차트(실제 재질은 metallic이 거의 0 아니면 1), 공중에 세운 판(그림자가 구 위에 떨어지고 닿는 점이 없어 그림자 bias 확인이 어려움).
- 고른 안: 재질을 드로우별 b0에 직접 둔다. 버린 안: 레이 씬처럼 b1 배열과 번호. 이유: 픽셀은 자기 표면의 재질만 읽는다. 레이 씬은 2차 광선이 다른 구와 교차해서 모두 모아야 했다.
- 처음 틀린 답: "반사가 있으니 b1에 모아야 한다". 래스터 PBR의 반사는 다른 물체를 찾지 않는다(직접광 specular는 이 표면, 환경 반사는 큐브맵).
- 레이 씬은 유지하지 않고 교체했다(로컬 태그 `ray-scene`). 이 엔진을 계속 학습의 바탕으로 쓸 것이라 한 번 만든 하드코딩 장면은 git 기록으로 남긴다.

### 11/18 직접광 PBR 항별 확인

같은 구 격자, 기본 카메라, 점광원 위치 `(0, 2, 3)`, 세기 π에서 `DirectLighting` 의 중간값을 디버그 뷰로 하나씩 출력했다. 앞줄은 비금속, 뒷줄은 금속이며 각 줄의 roughness는 왼쪽부터 0, 0.25, 0.5, 0.75, 1이다. 디버그 뷰는 광원 값과 `n·l` 을 곱하기 전 값이고, 1을 넘는 값은 흰색으로 잘린다.

| 출력 항 | 캡처(`--view`) | 화면에서 확인한 점 |
| --- | --- | --- |
| Schlick Fresnel `F` | [1](images/2026-11-18-pbr-fresnel.png) | 기본 배치에서 비금속의 `F` 는 `F0 = 0.04` 에 가까워 어둡다. 금속은 `F0` 에 base color를 쓰므로 금색으로 보인다. |
| GGX 분포 `D` | [2](images/2026-11-18-pbr-distribution-ggx.png) | roughness 0.25의 작은 밝은 점이 거칠기가 올라가며 퍼진다. 맨 왼쪽은 0(α = 0이면 n·h = 1 한 점 말고는 0), 맨 오른쪽은 바닥과 같은 `1 / PI` 다. |
| Smith 기하 감쇠 `G` | [3](images/2026-11-18-pbr-geometry-smith.png) | 광원이나 카메라 방향이 표면을 스치면 값이 작아져 구의 아래 경계와 실루엣이 어둡다. 거친 구에서는 어두워지는 범위가 넓다. 바닥은 멀수록(스치듯 볼수록) 어둡다. |
| 확산 반사 배분 `kDiffuse` | [4](images/2026-11-18-pbr-kdiffuse.png) | 금속의 `1 - metallic` 이 0이라 뒷줄이 검다. 앞줄과 바닥은 `1 - F` 가 둘 다 약 0.96이라 경계가 거의 안 보인다. |
| 확산 BRDF `kDiffuse * fDiff` | [5](images/2026-11-18-pbr-diffuse-brdf.png) | `fDiff = albedo / PI` 가 곱해져 앞줄의 붉은색과 바닥 텍스처가 드러난다. 뒷줄은 여전히 검다. |
| 정반사 BRDF `fSpec = DFG / (4 n·l n·v)` | [6](images/2026-11-18-pbr-specular-brdf.png) | 비금속은 roughness 0.25의 작은 흰 점 말고는 거의 검다. 금속은 금색 하이라이트가 오른쪽으로 갈수록 넓고 어두워진다. 바닥은 `F ≈ 0.04` 에 roughness 1이라 거의 검다. |
| BRDF `kDiffuse * fDiff + fSpec` | [7](images/2026-11-18-pbr-brdf.png) | 구가 평평하게 칠해지고 바닥 밝기가 광원과 상관없이 고르다. BRDF는 반사 비율일 뿐이라 빛의 양이 들어가지 않았다. |
| 최종 `BRDF × irradiance × n·l` | [0](images/2026-11-18-pbr-final.png) | 구의 광원 쪽이 밝고 아래 경계는 검다. 바닥은 광원 아래(화면 앞쪽)가 밝고 멀수록 어둡다. 맨 왼쪽 열에는 하이라이트가 없다. |

8장 모두 커밋 `d28f2fb` 의 임시 캡처 도구(`--view <번호> --capture <경로>`, 백버퍼를 UI 없이 1920×1080 PNG로 저장)로 찍었다. 도구는 이해하지 않은 코드라 다음 커밋에서 지웠고, 지금은 ImGui View 콤보에서 같은 번호를 골라 볼 수 있다.

- 고른 안: 노트의 관례 ②. BRDF에 Lambert의 1/π를 남기고, 광원 값을 빛을 수직으로 받는 면의 irradiance로 둔다(기본 세기 π). 버린 안: 12.1처럼 diffuse에서 1/π를 빼는 관례. 이유: 식과 코드가 노트와 일대일로 맞고, 12.1은 diffuse에서만 π를 빼고 specular는 그대로 둬 두 항의 비율이 π만큼 다르다. 강의는 정답이 아니라 참고 자료로 본다(사용자 결정).
- 고른 안: 항마다 디버그 뷰를 두고 값으로 확인한다(D의 roughness 1 구가 1/π = 81/255, F의 비금속이 0.04 = 10/255). 버린 안: 12.1 정답 화면과 나란히 비교(판단 2). 이유: π 관례와 HDR·감마 후처리가 달라 같은 화면이 나오지 않아, 비교하려면 한쪽 코드를 임시로 바꿔야 한다. 항별 확인이 어느 항이 틀렸는지까지 알려 준다.
- 처음 틀린 답(질의응답): π 관례에서 specular도 "π로 나눠야" 한다고 답했다(π를 곱해야 diffuse와 비율이 맞는다). Fresnel의 각도를 n·h로 답했다(v·h. 점광원에서는 구 전체에서 거의 같은 값이라 F 뷰가 구마다 한 색이다). α = 0의 가드를 "무한대 발산을 막는 것"으로 답했다(α = 0이면 n·h = 1에서 0/0인 NaN이 되고, 그 밖은 0이다).
- 처음 틀린 답: `DirectLighting` 이 BRDF(`kDiffuse * fDiff + fSpec`)를 그대로 돌려줬다. 화면은 7번과 같다. 반사율 방정식에서 점광원 하나만 남기면 BRDF에 들어오는 빛(`irradiance`)과 `n·l` 이 곱해진다. `n·l` 을 saturate한 값이 표면 뒤에서 오는 빛도 0으로 만든다.

### 11/18~19 스포트라이트 그림자 맵

Part 3 13.4의 스포트라이트 그림자 맵을 DX12 구 격자 장면에 옮겼다. 광원은 왼쪽 앞 위 `(-2, 4, 2.5)` 에서 격자 가운데 `(0, 0.4, 4.75)` 를 겨눈다. 그림자 맵은 2048², 광원 투영은 FOV 70°다. 사용자가 핵심 로직을 TODO 7개로 채웠다(원뿔 감쇠, 광원 행렬, DSV와 SRV, 그림자 PSO, 그림자 패스, 배리어 두 개, 가림 판정).

| 화면 | 캡처 | 화면에서 확인한 점 |
| --- | --- | --- |
| 최종 | [final](images/2026-11-19-shadow-final.png) | 구 10개가 광원 반대쪽(오른쪽 뒤)으로 그림자를 드리운다. 앞줄 구의 그림자 일부가 뒷줄 구 아래쪽에 닿는다. |
| Shadow factor 뷰 | [factor](images/2026-11-19-shadow-factor.png) | 1은 흰색, 0은 검정이다. 바닥에는 acne가 없다. 구의 명암 경계(n·l ≈ 0)를 따라 acne 띠가 있지만, 최종 화면에서는 n·l이 0에 가까워 거의 보이지 않는다. |
| 그림자 맵 내용(FOV 45°, 임시 빌드) | [map](images/2026-11-19-shadow-map-fov45.png) | 메인 패스를 광원 행렬과 1080 정사각형 뷰포트로 그리고 PS가 그 픽셀의 그림자 맵 깊이를 `(d - 0.97) / 0.03` 으로 늘려 출력했다. 가까울수록 어둡다. 맵 가장자리에서 구 세 개(앞줄 왼쪽, 앞줄 오른쪽, 뒷줄 왼쪽)가 잘려 FOV를 넓혔다. |

캡처는 Claude Code가 창을 PowerShell로 찍어 1920×1080 클라이언트 영역만 잘랐다(ImGui 창 포함).

- 고른 안: 스포트라이트. 버린 안: 점광원 그대로(큐브 그림자 맵 6면), 방향광(직교 투영). 이유: 그림자 맵 한 장은 투영 하나로 장면을 담는다. 13.4에서 배운 구조를 그대로 옮기고, 구 10개를 한 투영에 담을 수 있다.
- 고른 안: 그림자 맵 한 장, 프레임 경계에서 늘 `DEPTH_WRITE`. 그림자 패스 뒤 `DEPTH_WRITE → PIXEL_SHADER_RESOURCE`, `Close()` 전 백버퍼 배리어 옆에서 되돌린다. 버린 안: 프레임별 두 장, 되돌리는 배리어를 다음 프레임 그림자 패스 직전에 두기. 이유: GPU만 읽고 쓰고 프레임은 한 큐에서 차례로 실행돼 한 장이면 된다(메인 깊이 버퍼와 같은 판단). 프레임 경계의 상태를 하나로 정하면 백버퍼의 `PRESENT` 와 같은 약속이 된다.
- 고른 안: 텍스처 레지스터를 t0부터로 옮기고 힙을 0~2 텍스처, 3 그림자 맵, 4 ImGui 폰트로 둔다(칸 번호 = t 번호). 버린 안: 폰트를 3번에 두고 그림자 맵을 4번에 두기, 그림자 맵용 테이블을 따로 두기. 이유: 디스크립터 테이블은 "시작 칸부터 연속 N칸"이라 중간을 건너뛸 수 없다. 장면이 읽는 칸을 앞에 모으면 테이블 하나와 루트 파라미터 하나로 끝난다.
- 고른 안: SRV는 초기화 때 한 번 쓰고, 광원이 움직일 때 바뀌는 광원 행렬은 프레임별 b1에 넣는다. 버린 안: 광원이 움직일 때마다 SRV를 다시 쓰기. 이유: SRV는 "어느 자원을 어떤 형식으로 읽나"만 담는다. 셰이더 가시 힙은 프레임별로 나누지 않아서, 다시 쓰면 진행 중인 프레임이 읽는 칸을 덮어쓴다.
- 고른 안: 투영 FOV 70°. 버린 안: 45°(구 세 개가 맵 밖), 120°(13.4 값, 텍셀이 2.5배 커진다). 이유: 광원 뷰 공간에서 구마다 필요한 반각을 계산하니 최소 약 61°(뒷줄 왼쪽 구)였다. 광원을 옮길 여유를 두었다. 광원에서 보면 그림자 진 바닥은 그 구 뒤에 가려지므로, 그림자를 드리우는 물체만 맵 안에 들어오면 된다.
- 처음 틀린 답(질의응답): 읽기 상태로 `DEPTH_READ` 나 `COMMON` 을 떠올렸다. `DEPTH_READ` 는 출력 병합기가 깊이 테스트만 하는 읽기 전용 DSV 상태이고, PS가 SRV로 읽는 상태는 `PIXEL_SHADER_RESOURCE` 다. 되돌리는 배리어를 `ExecuteCommandLists` 뒤에 둔다고 답했다. 배리어도 리스트에 기록하는 명령이라 `Close()` 전이어야 한다. 폰트를 3번에 둔 채 `NumDescriptors` 만 1 늘리면 테이블에 폰트가 t3으로 끼고 그림자 맵(4번)은 빠진다. SRV를 프레임마다 다시 써야 한다고 답했다.
- 처음 틀린 답(코드): SRV 형식을 `D32_FLOAT` 로 줘서 `CreateShaderResourceView` 가 실패하고 디바이스가 제거됐다(ImGui 초기화 assert로 드러남). 형식을 고친 뒤에도 첫 인자를 `nullptr`(빈 SRV)로 두고 DSV를 만들지 않았다. 가림 판정에서 NDC z 대신 클립 z를 비교해 모든 픽셀이 그림자가 됐다. 겨눈 점 근처에서 클립 z는 약 4.6, 맵 깊이는 약 0.98이다.
- 검증 실험: 두 배리어를 빼면 기본 디버그 레이어는 조용하고 화면도 멀쩡해 보인다. GPU 기반 검증만 t3에 `Incompatible texture barrier layout`(`DEPTH_STENCIL_WRITE`)을 낸다. 되돌리는 배리어만 빼면 두 번째 프레임부터 기본 디버그 레이어가 before 상태 불일치를 낸다. DX11은 같은 텍스처를 DSV에서 풀고 SRV로 묶기만 하면 런타임이 막아 주던 일이다(13.4 [읽기 5]).
- 재현(12/07, 사용자 직접): 두 배리어를 빼고 GBV를 켜면 오류가 `Draw Index: [12]` 로 난다. 그림자 패스 11개(구 10 + 바닥)와 t3을 읽지 않는 스카이(11) 다음, t3을 처음 읽는 메인 패스 첫 구다. 광원을 매 프레임 180°/s로 돌려 그림자 맵 내용을 바꿔도 이 GPU에서는 화면 차이가 거의 보이지 않았다. 그림자 패스와 첫 t3 읽기 사이에 백버퍼 클리어·스카이 드로우가 끼어 있어 우연히 맞은 것으로 보며, 배리어 누락은 화면으로 검증할 수 없다는 근거로 남긴다. 첫 배리어(쓰기 → 읽기)만 빼도 기본 디버그 레이어가 오류를 낸다(되돌리는 배리어의 before `PIXEL_SHADER_RESOURCE` 가 장부상 `DEPTH_WRITE` 와 어긋나므로 첫 프레임부터일 것으로 예상하며, 시작 프레임은 확인하지 않았다).
- if와 삼항 연산자: 사용자가 warp 분기를 줄이려고 가림 판정을 삼항 연산자로 바꿨다. FXC O1 DXBC에서 if는 `if_nz` 분기, 삼항은 `lt`, `and` 로 나왔다(135 대 131 슬롯). 다만 양쪽이 `mov` 하나라 드라이버가 select로 바꾸는 경우가 많고, 분기가 남아도 갈라짐 비용이 거의 없다. 분기 안에 무거운 일이 있을 때 `[branch]`, `[flatten]` 으로 의도를 밝히는 것이 의미 있다고 정리했다.
- 작업 방식: 이 기능에서 TODO 형식을 바꿨다. 입력, 출력, 조건, 확인, 임시로 된 긴 머리말은 핵심이 묻혀 놓쳤다. 판단을 빈칸 바로 위 질문 한 줄로 두고 API 보일러플레이트를 미리 채우자 TODO 3~6을 한 번에 풀었다(`DEVELOPMENT.md` `작업 방식`).

### 11/19 PCF 적용 전후와 그림자 맵 해상도·깊이 bias 비교

#### PCF 적용 전후

적용 전 커밋 `1e5c92f` 의 한 텍셀 포인트 샘플링과 현재 고정 `3×3` PCF를 비교했다. 양쪽 모두 그림자 맵 2048×2048, NDC 깊이 bias `1e-4`, 기본 조명으로 맞췄다. 카메라는 아래 화질 비교와 같은 근접 구도다.

- 최종 셰이딩과 바닥 그림자 경계의 Shadow factor를 나란히 배치했다. Shadow factor는 동일 영역을 보간 없이 3배로 확대했다. 적용 전에는 경계가 검정과 흰색 사이에서 계단처럼 바뀌고, PCF를 적용하면 비교 결과가 평균되어 좁은 회색 전이가 생긴다. [PCF 적용 전후 비교](images/2026-11-19-pcf-before-after.png)
- 1920×1080 전체 화면. [한 텍셀 포인트 샘플링](images/2026-11-19-shadow-2048-point-bias-1e-4.png) · [3×3 PCF](images/2026-11-19-pcf-2048-bias-1e-4.png)

#### PIX 그림자 패스 시간

RTX 5070에서 PIX 2610.28로 해상도별 GPU 캡처 한 프레임을 재생했다. 기본 카메라와 조명, 1920×1080 출력, `3×3` PCF, 깊이 bias `1e-4` 를 기준으로 비교했다. Graphics Queue의 `EOP to EOP Duration` 에서 그림자 깊이 클리어 행과 바로 뒤 구 10개·바닥 1개 드로우를 읽었다. 다음 배리어는 합계 범위 밖이다.

| 그림자 맵 | 깊이 클리어 행 | 드로우 11개 합 | 구간 합 | 장면 PNG |
| --- | ---: | ---: | ---: | --- |
| 2048×2048 | 17.504 µs | 27.392 µs | 44.896 µs | [2048](images/2026-11-19-pcf-2048.png) |
| 256×256 | 13.824 µs | 15.104 µs | 28.928 µs | [256](images/2026-11-19-pcf-256.png) |

- 이 두 캡처에서 구간 합 차이는 15.968 µs(35.6%)였다. 각 값은 캡처한 한 프레임의 PIX 재생 결과다. 실제 실행 중 여러 프레임의 변동과 전체 프레임 시간은 측정 범위 밖이다.
- 두 이벤트 목록의 원본 화면과 구간 합을 한 장에 정리했다. [PIX 측정 화면](images/2026-11-19-pcf-pix-shadow-pass-timing.png)
- 원본 GPU 캡처(`pix-shadow-2048.wpix`, `pix-shadow-256.wpix`, 합계 약 40MB)는 용량 때문에 저장소에서 제외하고 작업 PC의 `tools/` 에만 보관한다. PIX가 저장한 PNG 두 장은 같은 `gAMA = 1.0` 태그를 사용한다.

#### Shadow acne 화질 비교

구 표면과 바닥 그림자가 크게 보이도록 카메라를 `(0, 1.22, 2.30)` 에 두고 `(0, 0.40, 4.12)` 를 바라봤다. 네 조합 모두 같은 카메라, 기본 조명, 1920×1080 출력, `3×3` PCF로 찍었다. 임시 Debug 빌드에서 UI를 숨기고 그림자 맵 해상도와 `SampleCmpLevelZero` 에 넘기는 NDC 깊이의 bias를 바꿨다.

| NDC 깊이 bias | 2048×2048 | 256×256 | 화면에서 확인한 점 |
| --- | --- | --- | --- |
| `1e-4` | [전체 화면](images/2026-11-19-pcf-2048-bias-1e-4.png) | [전체 화면](images/2026-11-19-pcf-256-bias-1e-4.png) | 2048에서는 주로 구의 명암 경계에 약한 줄무늬가 보인다. 256에서는 붉은 구의 밝은 면과 바닥에도 굵은 줄무늬가 나타난다. |
| `1e-3` | [전체 화면](images/2026-11-19-pcf-2048-bias-1e-3.png) | [전체 화면](images/2026-11-19-pcf-256-bias-1e-3.png) | 256에서 두드러지던 줄무늬가 대부분 줄어든다. 바닥 그림자 경계의 전이는 두 해상도 중 256에서 더 넓다. |

- 같은 600×464 픽셀 영역을 잘라 나란히 놓았다. [최종 셰이딩 비교](images/2026-11-19-pcf-bias-comparison.png) · [Shadow factor 비교](images/2026-11-19-pcf-bias-comparison-factor.png)
- Shadow factor 뷰에서 흰색은 빛을 받는 부분, 검정은 가려진 부분이다. `1e-4` 에서 2048에 남은 줄무늬와 `1e-3` 에서 달라진 그림자 경계를 확인할 수 있다.

#### 11/20 PIX Release 재측정 (참고 보관)

커밋 `9840d51` Release x64(셰이더 최적화 켬, RTX 5070, 드라이버 621.24, PIX 2610.28)에서 해상도별 단일 프레임 3개씩 재측정한 평균값이다(11월 제출본 본문에서는 제외하고 기록으로만 보관).

| 그림자 맵 | 구성 | 깊이 클리어 | 드로우 11개 합 | 구간 합 | 바닥 드로우 |
| --- | --- | ---: | ---: | ---: | ---: |
| 2048×2048 | Release 3회 평균 (최소~최대) | 22.283 µs | 27.221 µs | 49.504 µs (48.032~51.936) | 6.699 µs |
| 256×256 | Release 3회 평균 (최소~최대) | 19.392 µs | 15.488 µs | 34.880 µs (32.960~36.608) | 1.003 µs |

### 12/07 평탄한 Scene과 패스별 상수

- 구 격자와 바닥을 초기화 때 `Scene` 에 담고, 그림자와 메인 패스가 같은 항목 배열을 순회하도록 했다. 항목별로 메시 인덱스·월드 행렬·재질을 저장한다. 구 배치와 재질을 `DrawScene()` 에서 매 패스마다 계산하는 기존 방식은 구 격자에 렌더 경로가 묶이고, 다음 glTF 장면도 같은 경로로 그리기 어려워 제외했다. 메시 인덱스는 배열이 커질 때 기존 항목의 참조를 유지한다.
- `b0` 에는 모델 행렬, 법선 변환, 재질을 두고, `b1` 에는 뷰·투영과 메인 PS가 읽는 조명·디버그 값을 뒀다. 각 패스의 `b1` GPU 주소를 따로 기록해 광원 행렬과 카메라 행렬이 GPU 실행까지 둘 다 유지된다. 하늘 전용 `b1` 을 한 벌 더 쓰는 안도 검토했다. 카메라의 투영을 공유하고 기존 하늘 VS에서 이동 성분을 빼면 같은 화면을 얻을 수 있어 두 벌로 결정했다.
- `b0` 구조체는 288B에서 160B로 줄었고, 256B 정렬 단위로는 드로우당 512B에서 256B가 됐다. C++ `static_assert` 로 크기와 오프셋을 검사하고 FXC 출력의 HLSL 배치와 대조했다. 현재 프레임 예산은 `b0` 23칸과 `b1` 2칸으로 6,400B다.
- 프레임당 128KiB로 늘리는 안은 두 패스에 모두 그리는 항목 254개까지 담는다. 이후 장면을 위한 여유를 확보하려고 256KiB를 골랐다. 하늘 1칸과 패스 상수 2칸을 남기면 두 패스에 모두 그리는 항목 510개를 담고, `kFrameCount = 2` 에서 두 버퍼의 용량 합계는 512KiB다.
- RTX 5070의 Debug x64 실행에서 Esc 종료 코드 0, `[D3D12 WARNING]` 과 `[D3D12 ERROR]` 각각 0건을 확인했다. 1920×1080 기본 카메라·ImGui 기본값 캡처의 RGB 비교에서 차이는 FPS·프레임 시간 표시 77픽셀과 창 하단 양쪽 모서리 36픽셀에만 있었다. 두 캡처는 `C:\Jaemin\_captures\ComputerGraphicsDX12\` 의 `2026-12-07-baseline-before-scene-split.png` 와 `2026-12-07-after-scene-split.png` 다.

### 12/08 cgltf 최소 로더와 BoxTextured 단색 출력

- 화면: [BoxTextured 단색 출력](images/2026-12-08-gltf-box-textured-solid.png). 후면 컬링(`D3D12_CULL_MODE_BACK`, CW 앞면)을 켠 상태에서 실루엣과 세 면의 명암이 정상으로 보인다. 에셋은 Khronos 공식 `glTF-Sample-Assets` 의 `Models/BoxTextured/glTF/` (`BoxTextured.gltf`, `BoxTextured0.bin`)다.
- 고른 안(장면·하늘 분리): 구 격자(`CreateDemoScene`)와 glTF 로더(`LoadGltfScene`)가 모두 같은 `Scene` 타입을 만들어 반환하고, 앱 시작 인자(`--scene grid|box`)로 초기 장면을 선택한다. 하늘 구는 장면 메시 배열(`m_skyMeshIndex`)에서 떼어 내 `Engine` 의 `m_skyMesh` 로 분리했다. 버린 안: 하늘 구를 장면 메시 배열에 계속 두기. 이유: glTF 장면에는 구 메시가 없고, 하늘 구는 장면 데이터가 아니라 스카이 패스 전용 지오메트리다.
- 고른 안(RH → LH 및 와인딩): 로딩 시 정점(`position.z`, `normal.z`) 부호 반전, 변환 행렬 기저 변환($C M_{\text{rh}} C$), 삼각형 인덱스 `(i0, i2, i1)` 스왑으로 LH + CW 데이터로 정규화했다. 버린 안: 정점을 RH 그대로 두고 `SceneItem::world` 끝에만 `scale(1, 1, -1)` 을 곱하거나, glTF용 `FrontCounterClockwise` PSO를 따로 두기. 이유: 로딩 시 정규화하면 `world` 가 반사 행렬($\det = -1$)이 되지 않고 구 격자와 glTF가 같은 `Scene` · 같은 PSO 규약을 공유해 이후 탄젠트·미러링 추적이 단순해진다. 메시는 기존 `UPLOAD` 경로를 유지했다.
- 고른 안(노드 변환 누적): glTF의 열 우선 `matrix[16]` 을 전치 없이 `XMFLOAT4X4` 에 그대로 적재하고, TRS는 `S * R * T`, 계층 누적은 `local * parentWorld` 로 내려간 뒤 `SceneItem::world` 에 저장할 때 LH 기저 변환을 적용했다.
- 처음 틀렸다가 바로잡은 판단(학습 기록):
  - glTF `matrix[16]` 을 행 우선으로 쓰려면 전치해야 한다고 답했다. 열 우선 저장·열 벡터($M v$)와 행 우선 저장·행 벡터($v M$)가 함께 뒤집히므로 메모리 순서 그대로 복사하는 것 자체가 수학적 전치($M_{\text{col}}^T$)에 해당함을 이동·회전 사례로 확인했다.
  - RH → LH 행렬 변환에서 `translate.z` 만 뒤집으면 되는지 질문했다. `BoxTextured` 의 `node 0` 회전 행렬 반례(`v0` 좌표가 `(-0.5, -0.5, +0.5)` 로 틀어짐)로 회전 성분까지 바꾸는 기저 변환 $C M_{\text{rh}} C$ 가 필요함을 확인했다.
  - 계층 누적 코드에서 처음 `parentWorld * local` 로 썼다(사람 root를 월드로 옮긴 뒤 관절을 움직이는 좌표축 관점과 정점 변환 관점을 혼동). `BoxTextured` 는 자식 `node 1` 이 항등이라 겉으로 통과했지만, 자식 이동이 붙은 반례에서 부모 회전이 적용되지 않음을 확인하고 `local * parentWorld` 로 바로잡았다.
- 검증 결과(RTX 5070, Debug x64):
  - `--scene box`: `Loaded glTF: BoxTextured.gltf (1 meshes, 1 items)`, `det=1, v0=(-0.5, 0.5, -0.5), n0=(0, 1, 0)` 확인. Esc 종료 코드 0, `[D3D12 WARNING]` · `[D3D12 ERROR]` 각 0건. 캡처는 `C:\Jaemin\_captures\ComputerGraphicsDX12\2026-12-08-box-textured-solid.png` 와 `docs/portfolio/images/2026-12-08-gltf-box-textured-solid.png` 다.
  - 기본 구 격자: Esc 종료 코드 0, `[D3D12 WARNING]` · `[D3D12 ERROR]` 각 0건. 1920×1080 캡처(`C:\Jaemin\_captures\ComputerGraphicsDX12\2026-12-08-after-gltf-grid.png`)를 기준 캡처(`2026-12-07-after-scene-split.png`)와 RGB 비교한 결과 ImGui FPS 표시 영역 44픽셀 외 차이는 0픽셀이었다.

### 12/08 재질별 디스크립터 테이블·sRGB 입출력·DirectXTex 밉 체인

- 화면: [BoxTextured 최종](images/2026-12-08-gltf-box-textured.png) · [BoxTextured Base Color](images/2026-12-08-gltf-box-textured-basecolor.png) · [구 격자 sRGB](images/2026-12-08-sphere-grid-srgb.png). 공식 `CesiumLogoFlat.png` (`256×256`, 8비트 인덱스 PNG)을 `assets/models/BoxTextured/` 에 추가해 세 면의 UV 방향·색이 기준 뷰어 Base Color와 일치하고, ImGui 색은 이전과 동일하게 유지된다.
- 고른 안(루트 시그니처와 SRV 힙 선형 할당): 루트 파라미터를 4개(`0: b0`, `1: 공유 t0~t2`, `2: b1`, `3: 재질 t3`)로 나누고, 256칸 `m_srvHeap` 을 `0~2` 공유(`irradiance`, `environment`, `shadowMap`) → `3` ImGui 폰트 → `4~` 선형 할당(`AllocateSrvSlot()`, `4` 번 1×1 흰색 기본 텍스처, `5~` 장면 텍스처)으로 배치했다. 텍스처 없는 재질은 4번 칸(1×1 흰색)을 묶고 셰이더에서 `useAlbedoTexture` 분기를 제거해 `material.albedo * baseColorTexture` 로 통일했다. 버린 안: ImGui 폰트를 공유 테이블 중간에 두기(연속 테이블 불가), 재질 수만큼 `t` 레지스터를 늘리기(힙 칸과 레지스터 혼동), 텍스처 없는 재질에서 테이블 미바인딩(디버그 레이어 미초기화 테이블 오류).
- 고른 안(sRGB 입력과 CPU 밉 생성): `Texture::Load` 가 호출자로부터 `TextureLoadOptions{srgb, generateMips}` 를 받아 `WIC_FLAGS_FORCE_RGB | WIC_FLAGS_IGNORE_SRGB` 로 일관되게 `R8G8B8A8_UNORM` 로드 후 `srgb` 면 `OverrideFormat(MakeSRGB)` 를 적용하고, 2D·`mipLevels == 1`·1×1 초과일 때 `DirectX::GenerateMipMaps(..., TEX_FILTER_DEFAULT, 0, mipChain)` 으로 선형 공간 필터링된 전체 밉 체인을 생성한다. 기존 `GetCopyableFootprints` · `CopyTextureRegion` 루프, `D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES` 배리어, `CreateShaderResourceView` 의 `resourceDesc.MipLevels` 가 다중 밉 서브리소스를 그대로 처리한다. 버린 안: 정적 텍스처 자원을 `TYPELESS` 로 만들고 뷰에서만 `_SRGB` 지정하기(CPU 밉 생성 시 어차피 `Load` 가 `srgb` 여부를 알아야 해서 진실 공급원이 둘로 쪼개짐; UAV+SRV처럼 다중 뷰가 실제 필요할 때만 `TYPELESS` 사용).
- 고른 안(sRGB 출력과 RTV 분리): `FLIP_DISCARD` 스왑체인 버퍼 2장은 `R8G8B8A8_UNORM` 그대로 두고, `m_rtvHeap` 을 4칸으로 늘려 백버퍼마다 장면용 `R8G8B8A8_UNORM_SRGB` RTV(`0~1`)와 ImGui용 `R8G8B8A8_UNORM` RTV(`2~3`)를 따로 만들었다. `m_skyPipeline` · `m_meshPipeline` 은 `_SRGB`, ImGui는 `_UNORM` 을 쓰며 `DrawScene()` 뒤 ImGui 직전에 배리어·클리어 없이 `OMSetRenderTargets` 만 전환한다.
- 처음 틀렸다가 바로잡은 판단·디버깅 사례:
  - 힙 칸 번호와 셰이더 `t` 레지스터를 섞어 광원·재질별로 `t` 번호를 100개씩 비우는 안을 떠올렸다. 셰이더 `t` 레지스터는 한 드로우가 동시에 읽는 슬롯 수만 있으면 되고, 광원 그림자가 늘어도 `Texture2DArray` 나 Shadow Atlas로 `t2` 1칸을 유지함을 정리했다.
  - `m_skyPipeline` 의 `RTVFormats[0]` 을 입력 큐브맵 형식(`RGBA16F`)으로 답했다. PSO의 `RTVFormats[0]` 은 입력 텍스처가 아니라 출력 RTV 형식(`R8G8B8A8_UNORM_SRGB`)과 짝을 맞춰야 한다.
  - **DirectXTex `WIC_FLAGS_FORCE_SRGB` 함정**: `LoadFromWICFile` 에 `WIC_FLAGS_FORCE_SRGB` 를 넘겼더니 두 PNG 모두 `srgb=no` 로 로드돼 이중 감마가 걸렸다. `DirectXTex.h` 확인 결과 `WIC_FLAGS_FORCE_SRGB` 는 저장(`SaveToWICFile`) 전용 플래그였고, `WIC_FLAGS_FORCE_RGB | WIC_FLAGS_IGNORE_SRGB` 로드 후 `OverrideFormat(MakeSRGB)` 로 해결했다.
  - `MeshPixelShader.hlsl` 에서 `forceMipZero == 0` 삼항 분기를 반대로 써서 기본 실행에서 밉맵이 꺼지는 버그와 `GenerateMipMaps` 의 1×1·큐브맵 가드 및 `Check` 누락을 diff 리뷰로 잡았다.
- 검증 결과(RTX 5070, Debug x64):
  - 기본 디버그 레이어와 임시 GBV(`kEnableGpuBasedValidation = true`) 모두 `--scene box` · 기본 구 격자에서 Esc 종료 코드 0, `[D3D12 WARNING]` · `[D3D12 ERROR]` 각 0건(flip 모델 `_SRGB` RTV 허용 확인).
  - 콘솔 로그 확인: `CesiumLogoFlat.png (256x256, mips=9, srgb=yes)`, `cobblestone_albedo.png (1024x1024, mips=11, srgb=yes)`.
  - `BoxTextured` Base Color 뷰 픽셀을 원본 `CesiumLogoFlat.png` 와 비교한 결과 회색 `(220,220,220)` · 하늘색 `(108,173,223)` · 초록 `(92,135,39)` 모두 0/255 오차로 일치했고, ImGui 타이틀 바는 sRGB 전환 전후 모두 `(41,74,122)` 로 0/255 오차였다.
  - 구 격자 원거리 바닥 ROI(`1000×200`)에서 밉맵 ON(`2026-12-08-sphere-grid-srgb.png`)과 `Force mip 0` (`2026-12-08-sphere-grid-srgb-force-mip0.png`) 비교 시 `71,160 / 200,000` 픽셀 차이(`maxRGBSumDiff = 129`, `avgChannelDiff = 1.231`)를 확인했다.

### 12/09 정적 메시 DEFAULT 힙 업로드와 펜스 기반 지연 해제 큐

- 화면: 바뀌지 않는다(4번 화면 유지). 초기화 끝의 `WaitForGpu()` 를 없애고, 정점·인덱스 버퍼를 `UPLOAD` 힙에서 `DEFAULT` 힙으로 옮겼다.
- 고른 안(업로드 제출을 0번 칸의 프레임으로 다루기): `LoadResources()` 는 `m_frames[0]` 의 할당자로 업로드 명령을 기록한다. 제출 직후의 `Signal()` 값(시작 후 첫 값이라 1)을 그 칸의 `fenceValue` 와 모든 업로드 버퍼에 붙이고 `m_frameIndex` 를 1로 넘긴다. 첫 `Render()` 는 쓴 적 없는 1번 칸으로 기다리지 않고 시작하고, 0번 칸으로 돌아올 때 펜스 1을 기다린 뒤에야 할당자를 `Reset` 한다. 문제의 출발점: `WaitForGpu()` 만 지우면 첫 `Render()` 가 GPU가 아직 실행 중일 수 있는 업로드 명령의 할당자를 `Reset` 한다. 할당자는 기록된 명령 메모리를 갖고 있으므로 GPU가 읽는 도중에 지워진다. 덧붙여 백버퍼 번호(DXGI가 `Present` 로 돌림)와 `m_frameIndex`(엔진이 `% kFrameCount` 로 돌림)는 서로 독립이다. 이제 첫 프레임에서 둘은 1과 0으로 어긋나지만, RTV는 백버퍼 번호로, 할당자·상수 버퍼는 프레임 번호로 따로 고르므로 문제가 없다.
- 고른 안(지연 해제 큐): `Engine` 에 `std::deque<PendingRelease{fenceValue, ComPtr<ID3D12Resource>}>` 를 두고 넣는 입구는 `DeferRelease()` 하나로 했다. `Render()` 시작의 펜스 대기 직후 `ReleaseCompletedResources()` 가 `GetCompletedValue()` 를 기다림 없이 읽는다. 그 값 이하인 항목을 큐 앞에서부터 꺼내고, 처음 만나는 미완료 항목에서 멈춘다(펜스 값이 넣은 순서대로 커지므로). 꺼내는 순간 `ComPtr` 이 참조를 놓는다. 디스크립터는 참조 카운트가 없으므로 리소스를 놓는 시점을 펜스로 정한다. 사용자 질문은 "한 번만 도는 초기화 정리를 매 프레임 도는 `Render()` 에 넣는 게 맞나"였다. 이 함수는 업로드 전용이 아니라 리사이즈·자원 교체에도 쓸 일반 수명 서비스이고, 큐가 비면 비교 한 번으로 끝난다고 정리했다. ImGui에 `Pending releases` 개수를 표시한다.
- 고른 안(메시 `DEFAULT` 힙): `Mesh.cpp` 의 `CreateDefaultBuffer()` 는 `DEFAULT` 버퍼, 스테이징 `UPLOAD` 버퍼, `CopyBufferRegion` 을 묶는다. 정점·인덱스 버퍼 전환 배리어 두 개는 `ResourceBarrier` 한 번으로 기록한다. `Mesh::Create` 가 `Texture::Load` 처럼 `commandList` · `uploadBuffers` 를 받게 바꾸고, 하늘 메시 생성을 커맨드 리스트 `Reset` 뒤로 옮겼다. 업로드 버퍼는 구 격자 10개(텍스처 4 + 메시 3 × 2), box 8개(텍스처 4 + 메시 2 × 2)다. 반지름 1 구(96×64)는 정점 버퍼 201,760B, 인덱스 버퍼 147,456B다.
- 처음 틀렸다가 바로잡은 판단(학습 기록):
  - 필요한 상태로 `VERTEX_AND_CONSTANT_BUFFER` · `INDEX_BUFFER` · `COPY_SOURCE` · `COPY_DEST` 를 골랐다. 스테이징 버퍼는 `UPLOAD` 힙이라 `GENERIC_READ` 에 고정이다. 이 값은 읽기 상태 비트를 OR로 합친 것이라 `COPY_SOURCE` 가 이미 들어 있어서, `COPY_SOURCE` 로 전환할 일이 없다.
  - **`DEFAULT` 버퍼 시작 상태 경고**: 버퍼를 `COPY_DEST` 로 만들었더니 기본 디버그 레이어가 버퍼마다 `Ignoring InitialState D3D12_RESOURCE_STATE_COPY_DEST. Buffers are effectively created in state D3D12_RESOURCE_STATE_COMMON.` 경고를 냈다. 건수는 구 격자 6건, box 4건으로 `DEFAULT` 버퍼 수와 같았다. 같은 `COPY_DEST` 로 만든 텍스처에서는 경고가 없었다. 의문은 두 가지였다. `COMMON` 인 버퍼에 배리어 없이 복사가 됐고, 그 뒤의 `before = COPY_DEST` 배리어도 상태 불일치 오류 없이 통과했다. 답은 복사 명령이 처음 접근하는 순간 일어나는 `COMMON → COPY_DEST` 암묵 승격(implicit promotion)이었다. 사용자는 처음에 "생성 때 device가 알아서 `COPY_DEST` 로 만든다"고 이해했고, 상태가 바뀌는 시점은 생성이 아니라 GPU 접근 순간으로 바로잡았다. 시작 상태를 `COMMON` 으로 바꿔 경고를 0건으로 만들었다.
  - **버퍼와 텍스처의 차이(`Dimension`)**: MS 문서 [Using Resource Barriers to Synchronize Resource States](https://learn.microsoft.com/en-us/windows/win32/direct3d12/using-resource-barriers-to-synchronize-resource-states-in-direct3d-12) 의 표로 확인했다. 버퍼와 동시 접근 텍스처는 `COMMON` 에서 `DEPTH_WRITE` · `DEPTH_READ` 를 뺀 거의 모든 상태로 승격된다. 일반 텍스처는 `NON_PIXEL_SHADER_RESOURCE` · `PIXEL_SHADER_RESOURCE` · `COPY_DEST` · `COPY_SOURCE` 로만 승격된다. 승격은 `COMMON` 에서만 일어난다.
  - **decay**: `ExecuteCommandLists` 가 GPU에서 끝날 때 `COMMON` 으로 돌아가는 대상은 네 가지다. 복사 큐에서 접근한 리소스, 모든 큐의 버퍼(배리어로 바꾼 것 포함), `ALLOW_SIMULTANEOUS_ACCESS` 텍스처, 읽기 전용 상태로 암묵 승격된 리소스다. 이 프로젝트의 텍스처·그림자 맵·백버퍼는 어디에도 해당하지 않아 배리어로 정한 상태가 다음 프레임까지 남는다. 12/07 실험에서 그림자 맵을 되돌리는 배리어만 뺐을 때 두 번째 프레임부터 before 불일치가 났던 것과 맞는다. 메시 버퍼는 반대로 업로드 제출이 끝나면 `COMMON` 으로 돌아가고, 매 드로우에서 `VERTEX_AND_CONSTANT_BUFFER` · `INDEX_BUFFER` 로 다시 승격된다. 승격에는 GPU 동기화 대기가 없다.
  - 복사 뒤 배리어(`COPY_DEST → VERTEX_AND_CONSTANT_BUFFER` / `INDEX_BUFFER`)는 지금처럼 업로드 제출과 그리기 제출이 나뉜 구조에서는 decay 덕에 없어도 될 것으로 본다(문서 근거, 배리어를 빼는 실험은 하지 않았다). 그래도 쓰기 상태 `COPY_DEST` 에서는 승격이 안 되므로, 한 커맨드 리스트에서 업로드 직후 그리는 경우를 위해 남겼다.
- 외부 에이전트 리뷰(Codex·Gemini, 읽기 전용, 12/09):
  - 리뷰 결과: 둘 다 정상 경로의 펜스 값 흐름, 할당자 재사용, 지연 해제 조건, 버퍼 승격·decay와 배리어에 문제가 없다고 봤다.
  - 반영: 주석 표현 3곳을 고쳤다. "기본 힙 버퍼"로 범위를 좁혔고, decay 시점을 "GPU가 그 제출을 끝내면"으로 바꿨고, "커맨드 리스트와 디스크립터는 리소스 참조를 잡지 않는다"로 고쳤다. `DeferRelease()` 에는 펜스 값 비감소 `assert` 를 넣었다.
  - 반영하지 않은 지적(알려진 한계): `ExecuteCommandLists` 와 `DeferRelease` 루프 사이에서 예외(`Signal()` 의 `Check`, `deque` 할당 실패)가 나면, 지역 `uploadBuffers` 가 `~Engine()` 의 대기보다 먼저 풀린다(코드로 확인). 장치 오류나 원소 10개 할당 실패 같은 상황이라 실제 위험이 낮아 그대로 뒀다. 고친다면 펜스 값을 미리 정해 큐에 먼저 넣고 제출하는 안이 `try/catch` 안보다 단순하다. 빈 메시와 4GiB 초과 `UINT` 잘림은 이전 `UPLOAD` 경로에도 있던 문제다.
  - 직접 확인한 사실: ImGui 초기화에 같은 큐(`info.CommandQueue = m_commandQueue`)를 넘긴다. ImGui 1.92.9b 백엔드의 `ImGui_ImplDX12_UpdateTexture` 는 첫 폰트 텍스처 업로드 뒤 `Signal` 과 `WaitForSingleObject` 로 CPU를 막는다. 큐는 순서대로 실행되므로 첫 프레임은 결과적으로 장면 업로드 완료까지 기다린다. "업로드를 기다리지 않는다"는 말은 엔진의 프레임 칸 대기에 한정된다.
- 검증 결과(RTX 5070, Debug x64):
  - 기본 디버그 레이어와 임시 GBV(`kEnableGpuBasedValidation = true`) 모두 기본 구 격자 · `--scene box` 에서 창 닫기 종료 코드 0, `[D3D12 WARNING]` · `[D3D12 ERROR]` 각 0건이었다. 두 장면 캡처를 4번 화면과 눈으로 비교했고, 픽셀 비교는 하지 않았다.
  - 종료 시점의 지연 해제 큐는 두 장면 모두 0개였다(임시 출력과 ImGui `Pending releases 0`). 해제 루프를 비워 둔 상태에서는 4개가 남았다(메시 이전, 텍스처 업로드 버퍼만 있던 때).
