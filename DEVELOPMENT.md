# ComputerGraphicsDX12 개발 컨텍스트

DX11 강의(Part 2~4)에서 배운 내용을 DX12로 옮기며 발전시키는 포트폴리오 렌더러 프로젝트다. 사용자와 코딩 에이전트(Claude Code, Codex, Antigravity 등)가 프로젝트 컨텍스트와 규칙을 동기화하기 위해 읽고 갱신하는 공용 문서다.

| 문서 | 역할 |
| --- | --- |
| `DEVELOPMENT.md` | 에이전트 컨텍스트 동기화 본체(현재 구조, 다음 할 일, 작업 규칙, 빌드·검증법). 과거 장문 일지는 누적하지 않고 핵심 상태만 유지한다. |
| `README.md` | 외부 공개용 프로젝트 소개. 포트폴리오 동결 시점에 맞춰 갱신한다. |
| `AGENTS.md` / `CLAUDE.md` | 각 에이전트 진입 지침(`DEVELOPMENT.md` 참조). |
| `docs/ideas.md` | 진행 중 떠오르는 실험·기능 아이디어 단일 백로그. |
| `docs/portfolio/materials.md` | 기능 완료 시 남기는 설계 판단(고른 안·버린 안·이유)과 측정·디버깅 근거 모음. |
| `docs/archive/2026-11-development-log.md` | 2026-11 1차 제출(레이 씬~구 격자 그림자) 당시의 세부 개발 일지 보관본. |

## 1. 현재 구현 상태 요약

12/07에 기존 장면의 GBV 점검·기준 캡처와 `Scene`/패스 상수 분리를 마쳤고, 12/08에 하늘 메시 분리·`cgltf` 최소 로더에 이어 재질별 디스크립터 테이블(선형 할당)·sRGB 입출력 분리·`DirectXTex` 밉 체인(`BoxTextured` 베이스 컬러 출력)까지 완료했다. 12/09에 정적 메시 `DEFAULT` 힙 업로드와 펜스 기반 지연 해제 큐를 마쳤다. 12/10에 패스별 GPU 측정과 HDR 오프스크린·PBR Neutral 톤 매핑을 마쳤다.

- **프레임 자원**은 두 벌이다(`kFrameCount = 2`). 각 `FrameResource` 는 명령 할당자, 펜스 값, 256B 경계에 맞춰 쓰는 256KiB 선형 상수 업로드 버퍼를 갖는다. 상수 버퍼의 용량 합계는 512KiB다. 큐·커맨드 리스트·펜스·이벤트는 앱 전체에 하나다.
- **GPU 타임스탬프**는 큐 한 개의 주파수(`ticks/s`)와 공유 쿼리 힙 20칸을 쓴다. 그림자·하늘·메시·톤 매핑·ImGui의 시작과 끝을 프레임 칸마다 10개씩 기록해 해당 `FrameResource` 의 리드백 버퍼로 복사한다. 칸을 다시 쓸 때 이전 제출의 펜스를 기다리고 `hasTimestampSubmission` 을 확인해 읽는다. 사용자가 구현한 변환은 틱 차이를 정수로 먼저 구한 뒤 ms로 바꾼다.
- **초기화 업로드와 자원 수명**: `LoadResources()` 는 0번 칸 할당자로 하늘·텍스처·장면 업로드를 한 번에 기록한다. 제출 직후의 `Signal()` 값(1)을 그 칸의 `fenceValue` 와 모든 업로드 버퍼에 붙이고 `m_frameIndex` 를 1로 넘긴다(`WaitForGpu()` 없음). 업로드 버퍼는 `Engine` 의 지연 해제 큐(`std::deque<PendingRelease>`, 입구 `DeferRelease()`)에 들어간다. `Render()` 시작의 펜스 대기 직후 `ReleaseCompletedResources()` 가 `GetCompletedValue()` 이하 항목을 앞에서부터 놓는다. ImGui에 `Pending releases` 개수를 표시한다.
- **메시 버퍼**는 `DEFAULT` 힙이다. `COMMON` 으로 만들고(버퍼는 시작 상태가 무시되고 `COMMON` 으로 생성됨) 스테이징 `UPLOAD` 버퍼에서 `CopyBufferRegion` 으로 복사한다. 이때 `COPY_DEST` 로 암묵 승격되고, 배리어로 `VERTEX_AND_CONSTANT_BUFFER` / `INDEX_BUFFER` 로 바꾼다. 버퍼는 제출이 끝나면 `COMMON` 으로 decay하고 드로우마다 다시 승격된다. 텍스처는 decay하지 않는다.
- **장면 데이터**는 메시 배열, 텍스처 배열(`Scene::textures`), 평탄한 `SceneItem` 배열이다. 항목은 메시 인덱스, 월드 행렬, 재질, 베이스 컬러·MR·발광·AO·노멀 텍스처 인덱스를 가진다. 구 격자(`CreateDemoScene`)와 `cgltf` 로더(`LoadGltfScene`)가 모두 같은 `Scene` 타입을 반환하고, 앱 시작 인자(`--scene grid|box|mirror|helmet`)로 초기 장면을 선택한다. glTF 로딩 시 정점(탄젠트 포함)·행렬·인덱스를 LH + CW로 정규화한다. 베이스 컬러와 발광은 sRGB, MR·AO·노멀은 선형으로 읽고 이미지와 색 공간이 같으면 밉 체인을 공유한다. 그림자와 메인 패스는 같은 `DrawScene()` 으로 순회한다. 손전등은 별도 `Scene` 으로 로드하고 메인 메시 패스에서만 깊이 테스트를 적용해 그린다. 재질 테이블 중복 검사는 장면별로 하고 SRV 힙은 공유한다. 하늘 구(`m_skyMesh`)는 `Engine` 이 따로 갖는다.
- **루트 시그니처**와 셰이더 가시 SRV 힙은 각각 하나다. 파라미터 0은 드로우별 `b0` 루트 CBV(192B, 정렬 후 256B), 1은 PS의 공유 테이블 `t0~t2`(irradiance, environment, shadowMap), 2는 패스별 `b1` 루트 CBV(`PassConstants` 272B, 정렬 후 512B), 3은 드로우별 재질 테이블 `t3~t7`(베이스 컬러·MR·발광·AO·노멀), 4는 톤 매핑 입력 `t8`(HDR 장면)이다. SRV 힙은 256칸으로 `0~2` 번은 공유, `3` 번은 ImGui 폰트, `4` 번부터 텍스처 조합별로 연속 5칸씩 할당하고 마지막에 HDR 1칸을 둔다. 빈 칸의 SRV는 같은 흰색 리소스를 가리킨다. 정적 샘플러는 `s0`(선형 반복, 전체 밉)과 `s1`(그림자 비교, 흰색 테두리)이다.
- **sRGB 입출력과 밉 체인**에서 베이스 컬러 PNG는 `MakeSRGB` 와 `DirectX::GenerateMipMaps` 를 거쳐 선형 공간에서 필터링한 밉 체인을 갖는다. `FLIP_DISCARD` 스왑체인의 `R8G8B8A8_UNORM` 버퍼 2장에는 톤 매핑용 `_SRGB` RTV(`0~1`)와 ImGui용 `_UNORM` RTV(`2~3`)가 있다. 4번 RTV는 HDR 텍스처에 쓴다.
- **렌더 패스와 배리어**
  1. 그림자 패스는 `R32_TYPELESS` 2048² 단일 텍스처를 `DEPTH_WRITE` 로 쓰고 `PIXEL_SHADER_RESOURCE` 로 넘긴다. 메인 메시가 읽은 뒤 `Close()` 전에 `DEPTH_WRITE` 로 돌려놓는다.
  2. 스카이 패스는 깊이를 끄고 `CULL_MODE_FRONT` 로 구 안쪽에 환경 큐브맵을 그린다. 하늘 VS는 카메라 뷰의 회전만 적용한다. 출력은 선형 `R16G16B16A16_FLOAT` HDR RTV다.
  3. 메인 메시 패스는 같은 HDR RTV와 `D32_FLOAT` 깊이 버퍼에 그린다. Cook-Torrance 직접광 PBR과 `3×3` PCF를 적용하고 `Final` 에만 발광을 더한다. AO는 간접광을 붙일 때까지 디버그 뷰에서 확인한다. 조명 항별·재질 채널별 뷰와 `Force mip 0` 을 지원한다.
  4. 톤 매핑 패스는 HDR 텍스처를 `RENDER_TARGET` 에서 `PIXEL_SHADER_RESOURCE` 로 전환해 풀스크린 삼각형에서 읽는다. `Final` 은 [Khronos PBR Neutral](https://github.com/KhronosGroup/ToneMapping/tree/180b1a7bddec33f73fe41712a2963cc3ad8e5547/PBR_Neutral)로 압축하고, 디버그 뷰는 원래 값을 통과시킨다. `_SRGB` RTV가 선형 출력에 sRGB 인코딩을 적용한다. HDR 텍스처는 한 장을 공유하고 패스가 끝나면 `RENDER_TARGET` 으로 돌려놓는다.
  5. ImGui는 같은 백버퍼의 `_UNORM` RTV로 전환해 렌더링한 뒤, 백버퍼를 `PRESENT` 상태로 돌려놓는다.
- **현재 비어 있는 지점**은 IBL, 알파 마스크, 창 리사이즈다.

## 2. 다음 목표와 작업 인수인계

### 현재 목표 (2026-12-07 확정)

기준 로드맵(`C:\Jaemin\StudyAndJob\study\roadmap.md`) 3단계에 따라 **외부 `glTF 2.0` 정적 에셋을 기준 뷰어와 같은 경향으로 그리는 PBR 렌더러 + 최소 씬·수명 계층**을 완성하고 **1월 중하순에 1차 포트폴리오를 동결**한다.

권장 착수 순서 (2026-12-07 Codex·Gemini 토의 후 확정, 2026-12-10 범위 갱신). 2주차 안에 `BoxTextured` 를 띄운 뒤 그 화면을 회귀 기준으로 수명·디스크립터 인프라를 붙인다. 로더 버그와 자원 수명 버그를 따로 추적하기 위해서다.

| # | 작업 | 소요 | 완료 기준 | 목표 |
| --- | --- | --- | --- | --- |
| 1 | (완료 12/07) `다시 공부할 것` 핵심 점검 + GBV 배리어 실험 + 기존 장면 기준 캡처(코드 변경 없음, 캡처는 `C:\Jaemin\_captures\ComputerGraphicsDX12\2026-12-07-baseline-before-scene-split.png`) | 0.5일 | 그림자 맵 배리어 제거 시 기본 디버그 레이어와 GBV 로그 비교, 2번 회귀 비교용 캡처 확보 | 12/7주 |
| 2 | (완료 12/07) 구 격자를 평탄한 `Scene` 데이터로 분리 + `b0` 에서 `view`·`projection` 을 패스별 `PassConstants`(`b1`)로 분리 + 상수 버퍼 증설 | 2~3일 | 장면 픽셀 일치, 드로우당 `512B` → `256B`, Debug 경고·오류 0건 | 12/7주 |
| 3 | (완료 12/08) `cgltf` 최소 로더로 `BoxTextured` 단색 출력(메시는 기존 `UPLOAD` 경로 유지) | 2~3일 | 노드 변환·RH→LH·와인딩이 맞고 후면 컬링 상태에서 실루엣 정상 | 12/14주 |
| 4 | (완료 12/08) 재질별 디스크립터 테이블(선형 할당) + sRGB 입력·출력 + 베이스 컬러 밉(`DirectXTex`) | 3~4일 | `BoxTextured` 색·UV가 기준 뷰어 Base Color와 일치, LOD 0 강제 토글 | 12/14주 |
| 5 | (완료 12/09) `DEFAULT` 힙 메시 업로드 + 펜스 기반 지연 해제 큐 | 2~3일 | `WaitForGpu()` 없이 스테이징 회수, 4번 화면 유지, 경고 0건 | 12/21주 |
| 6 | (완료 12/10) 패스별 GPU 타임스탬프(`ID3D12QueryHeap`, 펜스 확인 후 리드백) + `R16G16B16A16_FLOAT` HDR 오프스크린 + PBR Neutral 톤 매핑 | 3~4일 | ImGui에 패스별 ms 표시, 1을 넘는 값이 롤오프되고 ImGui 색 정상, 톤 매핑 패스 ms 측정 | 12/21주 |
| 7 | (완료 12/14) 정점 `tangent` + 탄젠트 노멀 매핑 + MR·AO·Emissive 연결 | 3~4일 | `NormalTangentMirrorTest` 통과 후 `DamagedHelmet` 채널별 확인 | 12/28주 |
| 7.5 | (완료 12/14) glTF 손전등 모델로 스포트라이트 위치와 방향 시각화 | 미정 | ImGui에서 표시를 전환하고 위치·목표점을 움직여 모델이 광원을 따라가는지 확인한다. 표시 여부가 실제 조명과 그림자에 영향을 주지 않는다. | 작업 8 전 |
| 8 | 오프라인 specular IBL 프리필터링 + 컴퓨트 셰이더로 BRDF LUT 생성 + `DamagedHelmet` 기준 뷰어 비교 | 3~4일 | 생성한 LUT를 IBL에서 사용해 거칠기별 반사 차이를 확인하고, 같은 환경·톤 매퍼 조건으로 나란히 비교 컷을 남긴다 | 1/10 하드 컷 |
| 9 | 창 리사이즈(필수) 후 알파 마스크와 `Sponza` (선택) | 3~5일 | 필수 리사이즈 완료 기준은 표 아래에 명시한다. 선택 작업은 그림자 패스를 포함한 알파 마스크의 잎 컷아웃과 `Sponza` 대량 드로우의 패스별 ms를 확인한다 | 1/11주 |
| 10 | 측정 정리 + `README.md`·`docs/portfolio/materials.md` 마감 + 1차 동결 | 4~5일 | 패스별 GPU 시간표, 재현 절차, 지원하는 glTF 범위·에셋 출처 | 1/18주 |

- **타임스탬프를 6번으로 미룬 이유**: 구 10개 격자 규모에서는 패스별 시간이 클럭 변동·vsync 잡음보다 작아 전후 비교 근거가 되지 않는다. 톤 매핑 패스·IBL·`Sponza`·그림자 해상도처럼 측정할 거리가 생기는 6번 직전에 넣고, 그 전 성능 확인은 PIX로 한다.
- **창 리사이즈**는 다음 조건을 충족하면 완료다. 창 크기를 반복해서 바꿔도 백버퍼·깊이·HDR 타깃이 새 크기로 재생성되고 기존 HDR SRV 슬롯을 재사용하며, 장면과 ImGui가 정상 표시되고 Debug·GBV 경고·오류가 0건이다.
- 일정 여유가 줄어들면 `Sponza`, 알파 마스크 순으로 후속 작업으로 넘긴다. 8번 specular IBL, 9번 창 리사이즈, 10번 문서·측정 시간을 확보한다.
- **포트폴리오 최소선**은 1~8번, 9번의 창 리사이즈, 10번이다. `BoxTextured` 로딩·재질 바인딩, 미러 노멀 통과, `DamagedHelmet` IBL 기준 뷰어 비교, `DEFAULT` 업로드의 배리어·펜스 증거, 창 리사이즈 검증, 패스별 GPU 시간표를 남긴다.
- **sRGB 출력 방식(토의 결과)**: 스왑체인 버퍼는 `R8G8B8A8_UNORM` 으로 두고 장면용 RTV는 `_SRGB`, ImGui용 RTV는 `_UNORM` 으로 따로 만든다. 6번에서 톤 매핑 패스가 장면용 RTV에 쓰면 되므로 ImGui 경로를 두 번 고치지 않는다(flip 모델에서 `_SRGB` RTV 허용 여부는 착수 시 디버그 레이어로 확인).
- **기준 뷰어 비교 순서**: 실루엣·UV → 재질 채널(디버그 뷰) → 최종 조명. 최종 비교 때는 환경맵·회전·노출·톤 매퍼를 양쪽에서 명시적으로 맞춘다(Khronos 뷰어에 `KHR_PBR_NEUTRAL` 선택지가 있음, 기본값은 확인 필요).
- **직접 확인한 사실**: `kloofendal_specular.dds` 는 roughness prefilter가 아닌 mip 1개짜리이고 BRDF LUT 파일은 없다(8번에서 새로 만들어야 함). `DamagedHelmet`·`BoxTextured` 에는 `TANGENT` 속성이 없고 `NormalTangentMirrorTest` 에는 있다(Helmet은 탄젠트 생성 필요, MikkTSpace 등). 오프라인 IBL 도구의 큐브 방향·roughness→LOD 규약은 확인 필요.
- **컴퓨트 셰이더 첫 적용**은 8번 BRDF LUT 생성이다. 2D 디스패치로 LUT를 생성하고 IBL에서 읽는 과정까지 실습한 뒤 톤 매핑의 Compute 전환 여부를 판단한다. 1차 동결 빌드는 현재 픽셀 셰이더 톤 매핑을 사용한다.

### 1차 동결 직후 MSAA 실험

- 기존 1x 경로와 4x 경로를 비교한다. 4x 경로는 하늘·메시의 PSO와 HDR 색상·깊이 타깃의 샘플 설정을 맞추고, 선형 HDR 색상을 `ResolveSubresource` 로 기존 1x HDR 텍스처에 resolve한 뒤 톤 매핑한다. 그림자·톤 매핑·ImGui·스왑체인은 1x로 두고 ImGui에 4x 깊이 뷰가 바인딩되지 않게 한다.
- 같은 카메라·해상도·조명에서 실루엣 확대 컷을 남기고, Release에서 장면 렌더링과 resolve의 합계 GPU 시간 및 추가 타깃 메모리를 비교한다. Debug·GBV 경고·오류 0건을 확인한다.

### 최신 인수인계 (항상 최신 1건만 덮어써서 유지)

- 7번의 탄젠트 읽기·LH 변환과 노멀 매핑을 확인했다. `ResolveWorldNormal()` 은 선형 RGB를 디코딩하고 보간된 탄젠트를 직교화한 뒤 월드 법선을 만든다. `--scene mirror` 의 RenderDoc 픽셀 (686, 620)에서 월드 법선 Z는 약 -0.448로 계산값과 일치했다. ImGui `Normal map` 과 `World normal` 에서 샘플과 변환 결과를 볼 수 있다.
- `--scene helmet` 에서 MikkTSpace 출력을 `ApplyCornerTangents()` 로 정점에 반영한다. 꼭짓점 46,356개를 RH·LH 양쪽에서 비교했고, Helmet에서 정점 14,556개를 유지했다. RenderDoc의 (960, 540)에서 탄젠트 부호는 0에서 -1로 바뀌었고 월드 법선은 TBN 계산값과 일치했다. Debug x64의 기본 디버그 레이어와 별도 GBV 빌드에서 `helmet`·`mirror`·`box`·`grid` 가 정상 종료했고 D3D12 경고·오류는 0건이었다.
- 12/14 작업 7을 마쳤다. 사용자가 재질 테이블 공유와 흰색 SRV 재사용, MR 채널과 계수, AO 강도 보간, Final 전용 발광 합성을 결정했다. 기본 Debug와 별도 GBV 검증 빌드에서 네 장면이 정상 종료했고 D3D12 경고·오류는 0건이었다. 광원 세기 0에서 헬멧의 발광을 끄면 HDR Final의 49,294픽셀이 바뀌고 BRDF·Fresnel은 동일했다.
- `DirectLighting()` 은 항상 직접광을 반환하고 중간값을 `out LightingDebugData` 에 기록한다. `main()` 은 디버그 뷰를 먼저 반환하고 마지막에 직접광과 발광을 합친다. 별도 Debug GBV 빌드에서 네 장면의 17개 뷰 모두 리팩터링 전후 HDR 출력이 바이트 단위로 일치했다.
- 12/14 작업 7.5를 마쳤다. `MakeFlashlightWorld()` 는 렌즈를 원점에 놓고 축소·전방 보정 후 광원 뷰의 역행렬을 적용한다. 목표점 7개에서 렌즈 위치 오차는 최대 약 2.4×10⁻⁷이었다. 별도 GBV 빌드에서 `Show flashlight` 를 켜고 끈 두 프레임의 그림자 맵이 일치했다. 원뿔·기즈모와 Scene 구조 개편은 보류한다.
- 작업 8은 헬멧 한 픽셀에서 `albedo`, `irradiance`, `n·l` 과 출사 radiance의 관계를 복습하고 환경광으로 확장한다. IBL 간접광에 AO를 적용하고 직접광과 발광은 그대로 둔다. IBL 디버그 뷰를 추가할 때는 직접광 뷰의 조기 반환 범위를 좁힌다.

## 3. 다시 공부할 것 (면접 구술 체크리스트)

사용자가 코드 없이 설명할 수 있는지 확인하는 목록이다. 끝낸 항목은 지우거나 `확인함` 으로 바꾼다.

- **펜스와 프레임 자원**: 프레임 시작 `WaitForFenceValue(frame.fenceValue)` 와 끝 `Signal()` 이 보장하는 것, vsync 환경에서 진행 중 프레임이 2개로 잡히는 이유(`Engine::Render()`, `FrameResource.*`).
- **업로드 버퍼 지연 해제**: `ExecuteCommandLists` 뒤 GPU가 그 펜스 값을 지나야 업로드 버퍼와 할당자를 다시 쓸 수 있는 이유, 업로드 제출을 0번 칸의 프레임으로 다루는 이유(`Engine::LoadResources()`, `Engine::ReleaseCompletedResources()`).
- **카메라 roll**: 자기 축 회전 누적 시 지평선이 기우는 이유와 월드 y축 yaw로 막는 원리.
- **GPU 기반 검증(GBV)**: 확인함(2026-12-07). 기본 디버그 레이어는 `InitialState` 와 앞선 배리어의 `after` 로 자원 상태 장부를 두고 `ExecuteCommandLists` 에서 배리어 `before` 를 맞대 보므로 배리어 하나만 빼면 잡지만, 디스크립터 테이블로 읽는 순간의 상태는 GBV만 잡는다.
- **UPLOAD 힙과 DEFAULT 힙**: 정적 정점·인덱스 버퍼를 `UPLOAD` 힙에 두면 손해인 이유, 버퍼의 암묵 승격과 decay가 텍스처와 다른 점(`Mesh.cpp`).
- **그림자 화질 용어**: shadow acne와 bias, peter panning, 저해상도 그림자 맵에서 PCF 경계가 넓어지는 이유.
- **DX11 실습 완료 후 DX12 적용 예정 개념**: sRGB·감마, HDR·톤 매핑, 밉맵, 노멀 매핑, IBL, GS(기피 이유와 대체법)·테셀레이션, 컴퓨트 셰이더 기초는 DX11(Part 3·Part 4 14장)에서 실습을 마쳤으며 DX12 구현과 함께 설명력을 굳힌다(렌더 그래프·바인드리스·메시 셰이더는 1차 범위 밖).

## 4. 작업 방식과 아키텍처 가드레일

- **학습 주도 구현(`/learn-then-code`)**: 깊게 구역(프레임·업로드 자원 수명, 배리어와 자원 흐름, 루트 시그니처와 디스크립터, 좌표·색 공간 변환, 측정 실험)은 에이전트가 설계를 먼저 확정하지 않는다. 보일러플레이트(구조체 기본값, 핸들 계산, UI 연결 등)는 에이전트가 채우고, 핵심 판단 자리나 수식만 짧은 한 줄 질문과 함께 `TODO(학습):` (`___`)로 비워 사용자가 채우게 한다. 완료 후 TODO 표시를 일반 주석으로 정리한다.
- **기록 관리**: 기능을 마치고 커밋할 때 `docs/portfolio/materials.md` 에 화면·고른 안·버린 안·이유·시행착오를 짧게 남기고, 이 문서(`DEVELOPMENT.md`)는 1절 상태 요약과 2절 최신 인수인계만 간결하게 갱신한다.
- **외부 에셋 원칙**: 런타임 입력 포맷은 `glTF 2.0` 하나로 고정한다(`cgltf` 또는 `fastgltf` 로 파싱만 맡기고 버퍼 배치·좌표 변환·재질 연결은 직접 구현). FBX·FAB 에셋은 Blender 등에서 오프라인 변환해 사용한다. 강의 코드·실습 정답은 복사하지 않는다.
- BRDF LUT 생성 이후의 **컴퓨트 셰이더 적용**은 CPU 병목이나 비래스터 연산 수요(밉맵 생성, 블룸 블러, 컬링, 파티클 등)를 근거로 판단한다.
- **확장과 과설계 금지선**: 1차 동결 전 도중에 떠오르는 아이디어는 `docs/ideas.md` 에만 메모하고 옆길로 새지 않는다. 동결 직후 MSAA 비교 실험을 마치고, 높이맵 지형 적응형 테셀레이션 LOD(`CPU 고밀도 VS` 대 `HS/DS`), 스켈레탈 애니메이션(직전에 Part 4 17장만 발췌 수강), 컴퓨트 파티클, 스텐실 컷아웃, 평면 반사 클리핑 중 한 번에 하나씩 진행한다. GS는 엔진에 구현하지 않는다. 범용 에디터·기즈모, ECS, 다중 API용 RHI 추상화, 멀티스레드 커맨드 녹화, 초반 프리리스트 할당기·풀 렌더 그래프·커스텀 메모리 할당기·비동기 로딩·DXC/바인드리스/메시 셰이더는 1차 범위에서 제외한다.

## 5. 빌드, 코드 스타일, 검증

- **기준 자료**: 전체 로드맵 `C:\Jaemin\StudyAndJob\study\roadmap.md`, 방향 검토본 `C:\Jaemin\_reviews\engine-direction\`, DX11 참고 저장소 `C:\Jaemin\ComputerGraphicsDX11_Part2` · `Part3` · `Part4`.
- **솔루션 탐색기 필터**: 파일을 추가·삭제·이동할 때 `ComputerGraphicsDX12.vcxproj` 와 `ComputerGraphicsDX12.vcxproj.filters`(`Application`, `Renderer`, `Resources`, `Common`, `Shaders`, `Assets`, `Configuration`)를 반드시 함께 맞춘다. 새 `.hlsl` 은 진입점 `main` 과 단계별 `ShaderType`(FXC SM 5.1)을 등록하고 `.hlsli` 는 `None` 으로 둔다.
- **빌드와 실행** (Visual Studio 18, MSVC v145, vcpkg `x64-windows`):
  ```powershell
  & 'C:\Program Files\Microsoft Visual Studio\18\Community\MSBuild\Current\Bin\amd64\MSBuild.exe' .\ComputerGraphicsDX12.sln /p:Configuration=Debug /p:Platform=x64 /m /v:minimal
  .\x64\Debug\ComputerGraphicsDX12.exe
  ```
- **코드 스타일**: C++17, UTF-8(BOM 없음), `.clang-format`(공백 4칸, 80자), 타입·함수 `PascalCase`, 지역 변수 `camelCase`, 멤버 `m_`, 상수 `k` 접두사. C++·HLSL 주석은 한국어 `~한다` 체로 쓴다.
- **검증**: Debug 빌드 실행 시 기대 화면과 정상 종료, stderr 내 `[D3D12 WARNING]` / `[D3D12 ERROR]` 0건을 확인한다. 디스크립터 테이블 리소스 배리어를 바꿨을 때는 `kEnableGpuBasedValidation` 을 잠시 켜서 확인한다. 디버거는 RenderDoc(`C:\Tools\RenderDoc_1.47_64`)과 PIX(`C:\Program Files\Microsoft PIX\2610.28\WinPix.exe`)를 사용한다.
