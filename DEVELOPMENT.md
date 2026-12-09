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

12/07에 기존 장면의 GBV 점검·기준 캡처와 `Scene`/패스 상수 분리를 마쳤고, 12/08에 하늘 메시 분리·`cgltf` 최소 로더에 이어 재질별 디스크립터 테이블(선형 할당)·sRGB 입출력 분리·`DirectXTex` 밉 체인(`BoxTextured` 베이스 컬러 출력)까지 완료했다. 12/09에 정적 메시 `DEFAULT` 힙 업로드와 펜스 기반 지연 해제 큐를 마쳤다.

- **프레임 자원**은 두 벌이다(`kFrameCount = 2`). 각 `FrameResource` 는 명령 할당자, 펜스 값, 256B 경계에 맞춰 쓰는 256KiB 선형 상수 업로드 버퍼를 갖는다. 상수 버퍼의 용량 합계는 512KiB다. 큐·커맨드 리스트·펜스·이벤트는 앱 전체에 하나다.
- **초기화 업로드와 자원 수명**: `LoadResources()` 는 0번 칸 할당자로 하늘·텍스처·장면 업로드를 한 번에 기록한다. 제출 직후의 `Signal()` 값(1)을 그 칸의 `fenceValue` 와 모든 업로드 버퍼에 붙이고 `m_frameIndex` 를 1로 넘긴다(`WaitForGpu()` 없음). 업로드 버퍼는 `Engine` 의 지연 해제 큐(`std::deque<PendingRelease>`, 입구 `DeferRelease()`)에 들어간다. `Render()` 시작의 펜스 대기 직후 `ReleaseCompletedResources()` 가 `GetCompletedValue()` 이하 항목을 앞에서부터 놓는다. ImGui에 `Pending releases` 개수를 표시한다.
- **메시 버퍼**는 `DEFAULT` 힙이다. `COMMON` 으로 만들고(버퍼는 시작 상태가 무시되고 `COMMON` 으로 생성됨) 스테이징 `UPLOAD` 버퍼에서 `CopyBufferRegion` 으로 복사한다. 이때 `COPY_DEST` 로 암묵 승격되고, 배리어로 `VERTEX_AND_CONSTANT_BUFFER` / `INDEX_BUFFER` 로 바꾼다. 버퍼는 제출이 끝나면 `COMMON` 으로 decay하고 드로우마다 다시 승격된다. 텍스처는 decay하지 않는다.
- **장면 데이터**는 메시 배열, 텍스처 배열(`Scene::textures`), 평탄한 `SceneItem` 배열이다. 항목은 메시 인덱스, 월드 행렬, 재질, `baseColorTextureIndex` 를 가진다. 구 격자(`CreateDemoScene`)와 `cgltf` 로더(`LoadGltfScene`)가 모두 같은 `Scene` 타입을 반환하고, 앱 시작 인자(`--scene grid|box`)로 초기 장면을 선택한다. glTF 로딩 시 정점·행렬·인덱스를 LH + CW로 정규화하고 `baseColorTexture` 를 중복 제거해 sRGB·전체 밉 체인으로 로드한다. 그림자와 메인 패스는 같은 `DrawScene()` 으로 순회하며, 하늘 구(`m_skyMesh`)는 `Engine` 이 따로 갖는다.
- **루트 시그니처**와 셰이더 가시 SRV 힙은 각각 하나다. 파라미터 0은 드로우별 `b0` 루트 CBV(160B, 정렬 후 256B), 파라미터 1은 PS의 공유 테이블 `t0~t2`(3칸: `irradiance`, `environment`, `shadowMap`), 파라미터 2는 패스별 `b1` 루트 CBV(`PassConstants` 272B, 정렬 후 512B, `forceMipZero` 포함), 파라미터 3은 드로우별 재질 테이블 `t3`(1칸: `baseColorTexture`)다. SRV 힙은 256칸이며 `0~2` 번 공유, `3` 번 ImGui 폰트, `4` 번부터 `AllocateSrvSlot()` 선형 할당(`4` 번 1×1 흰색 기본 텍스처, `5~` 장면 텍스처)이다. 텍스처 없는 재질은 4번 칸을 묶어 셰이더에서 `material.albedo * baseColorTexture` 로 통일한다. 정적 샘플러는 `s0`(선형 반복, 전체 밉)과 `s1`(그림자 비교, 흰색 테두리)이다.
- **sRGB 입출력과 밉 체인**: 베이스 컬러 PNG는 `WIC_FLAGS_FORCE_RGB | WIC_FLAGS_IGNORE_SRGB` 로 로드 후 `OverrideFormat(MakeSRGB)` 로 `_SRGB` 리소스를 만들고, `DirectX::GenerateMipMaps` 로 선형 공간 필터링된 전체 밉 체인을 생성해 업로드한다. 스왑체인(`FLIP_DISCARD`) 버퍼 2장은 `R8G8B8A8_UNORM` 으로 유지하고 `m_rtvHeap` 4칸에 장면용 `_SRGB` RTV(`0~1`)와 ImGui용 `_UNORM` RTV(`2~3`)를 분리했다. `m_skyPipeline` · `m_meshPipeline` 은 `_SRGB`, ImGui는 `_UNORM` 을 쓰며 ImGui 직전에 배리어·클리어 없이 `OMSetRenderTargets` 만 전환한다.
- **렌더 패스와 배리어**:
  1. 스포트라이트 그림자 패스: `R32_TYPELESS` 2048² 단일 텍스처(DSV `D32_FLOAT`, SRV `R32_FLOAT` `t2`). 프레임 경계 상태는 항상 `DEPTH_WRITE` 이며, 패스 직후 `PIXEL_SHADER_RESOURCE` 로 전환했다가 `Close()` 전에 `DEPTH_WRITE` 로 되돌린다.
  2. 스카이 패스는 깊이 테스트·쓰기를 끄고 `CULL_MODE_FRONT` 로 구 안쪽 면에 환경 큐브맵을 장면용 `_SRGB` RTV에 그린다. 하늘 VS는 카메라 뷰의 회전만 적용한다.
  3. 메인 메시 패스는 `DEPTH_WRITE` 상태의 단일 `D32_FLOAT` 깊이 버퍼와 장면용 `_SRGB` RTV를 쓴다. Cook-Torrance 직접광 PBR과 고정 `3×3` PCF 그림자를 적용한다. 확산항에 `1/π` 를 포함하고 항별·`Base color` 디버그 뷰와 `Force mip 0` 토글을 지원한다.
  4. ImGui 패스: 장면 뒤(`PRESENT` 배리어 직전) 백버퍼의 `_UNORM` RTV로 전환해 렌더링한다. UI 문구는 영어로 작성한다(기본 폰트 한글 미지원).
- **현재 비어 있는 지점(3단계 해결 대상)**: 정점 `tangent` 부재, 오프스크린 HDR·톤 매핑 부재(선형 HDR 하늘이 `_SRGB` 백버퍼에 직접 출력돼 1 초과 값이 잘림), 패스별 GPU 타임스탬프·IBL·노멀/MR/AO/Emissive·창 리사이즈 미구현.

## 2. 다음 목표와 작업 인수인계

### 현재 목표 (2026-12-07 확정)

기준 로드맵(`C:\Jaemin\StudyAndJob\study\roadmap.md`) 3단계에 따라 **외부 `glTF 2.0` 정적 에셋을 기준 뷰어와 같은 경향으로 그리는 PBR 렌더러 + 최소 씬·수명 계층**을 완성하고 **1월 중하순에 1차 포트폴리오를 동결**한다.

권장 착수 순서 (2026-12-07 Codex·Gemini 2라운드 토의 후 확정). 원칙은 인프라를 다 끝내고 glTF로 가지 않고, 2주차 안에 `BoxTextured` 를 띄운 뒤 그 화면을 회귀 기준으로 수명·디스크립터 인프라를 붙이는 것이다. 로더 버그와 자원 수명 버그를 따로 추적하기 위해서다.

| # | 작업 | 소요 | 완료 기준 | 목표 |
| --- | --- | --- | --- | --- |
| 1 | (완료 12/07) `다시 공부할 것` 핵심 점검 + GBV 배리어 실험 + 기존 장면 기준 캡처(코드 변경 없음, 캡처는 `C:\Jaemin\_captures\ComputerGraphicsDX12\2026-12-07-baseline-before-scene-split.png`) | 0.5일 | 그림자 맵 배리어 제거 시 기본 디버그 레이어와 GBV 로그 비교, 2번 회귀 비교용 캡처 확보 | 12/7주 |
| 2 | (완료 12/07) 구 격자를 평탄한 `Scene` 데이터로 분리 + `b0` 에서 `view`·`projection` 을 패스별 `PassConstants`(`b1`)로 분리 + 상수 버퍼 증설 | 2~3일 | 장면 픽셀 일치, 드로우당 `512B` → `256B`, Debug 경고·오류 0건 | 12/7주 |
| 3 | (완료 12/08) `cgltf` 최소 로더로 `BoxTextured` 단색 출력(메시는 기존 `UPLOAD` 경로 유지) | 2~3일 | 노드 변환·RH→LH·와인딩이 맞고 후면 컬링 상태에서 실루엣 정상 | 12/14주 |
| 4 | (완료 12/08) 재질별 디스크립터 테이블(선형 할당) + sRGB 입력·출력 + 베이스 컬러 밉(`DirectXTex`) | 3~4일 | `BoxTextured` 색·UV가 기준 뷰어 Base Color와 일치, LOD 0 강제 토글 | 12/14주 |
| 5 | (완료 12/09) `DEFAULT` 힙 메시 업로드 + 펜스 기반 지연 해제 큐 | 2~3일 | `WaitForGpu()` 없이 스테이징 회수, 4번 화면 유지, 경고 0건 | 12/21주 |
| 6 | 패스별 GPU 타임스탬프(`ID3D12QueryHeap`, 펜스 확인 후 리드백) + `R16G16B16A16_FLOAT` HDR 오프스크린 + 톤 매핑 패스 | 3~4일 | ImGui에 패스별 ms 표시, 1을 넘는 값이 롤오프되고 ImGui 색 정상, 톤 매핑 패스 ms 측정 | 12/21주 |
| 7 | 정점 `tangent` + 탄젠트 노멀 매핑 + MR·AO·Emissive 연결 | 3~4일 | `NormalTangentMirrorTest` 통과 후 `DamagedHelmet` 채널별 확인 | 12/28주 |
| 8 | 오프라인 전처리 IBL(prefiltered specular 밉 체인 + BRDF LUT) + `DamagedHelmet` 기준 뷰어 비교 | 3~4일 | 거칠기별 반사 차이, 같은 환경·톤 매퍼 조건의 나란히 비교 컷 | 1/10 하드 컷 |
| 9 | 알파 마스크(그림자 패스 포함) + 창 리사이즈(백버퍼·깊이·HDR 타깃 일괄 재생성) + `Sponza` | 3~5일 | 리사이즈 반복 경고 0건, 잎 컷아웃, 대량 드로우 패스별 ms | 1/11주 |
| 10 | 측정 정리 + `README.md`·`docs/portfolio/materials.md` 마감 + 1차 동결 | 4~5일 | 패스별 GPU 시간표, 재현 절차, 지원하는 glTF 범위·에셋 출처 | 1/18주 |

- **타임스탬프를 6번으로 미룬 이유**: 구 10개 격자 규모에서는 패스별 시간이 클럭 변동·vsync 잡음보다 작아 전후 비교 근거가 되지 않는다. 톤 매핑 패스·IBL·`Sponza`·그림자 해상도처럼 측정할 거리가 생기는 6번 직전에 넣고, 그 전 성능 확인은 PIX로 한다.
- **일정이 밀릴 때 자르는 순서**: `Sponza` → 창 리사이즈 → 알파 마스크. specular IBL은 자르지 않는다(금속 반사가 빠지면 기준 뷰어 비교가 성립하지 않는다). 10번 문서·측정 기간은 고정한다.
- **포트폴리오 최소선**: 1~8번 + 10번. `BoxTextured` 로딩·재질 바인딩, 미러 노멀 통과, `DamagedHelmet` IBL 기준 뷰어 비교, `DEFAULT` 업로드의 배리어·펜스 증거, 패스별 GPU 시간표.
- **sRGB 출력 방식(토의 결과)**: 스왑체인 버퍼는 `R8G8B8A8_UNORM` 으로 두고 장면용 RTV는 `_SRGB`, ImGui용 RTV는 `_UNORM` 으로 따로 만든다. 6번에서 톤 매핑 패스가 장면용 RTV에 쓰면 되므로 ImGui 경로를 두 번 고치지 않는다(flip 모델에서 `_SRGB` RTV 허용 여부는 착수 시 디버그 레이어로 확인).
- **기준 뷰어 비교 순서**: 실루엣·UV → 재질 채널(디버그 뷰) → 최종 조명. 최종 비교 때는 환경맵·회전·노출·톤 매퍼를 양쪽에서 명시적으로 맞춘다(Khronos 뷰어에 `KHR_PBR_NEUTRAL` 선택지가 있음, 기본값은 확인 필요).
- **직접 확인한 사실**: `kloofendal_specular.dds` 는 roughness prefilter가 아닌 mip 1개짜리이고 BRDF LUT 파일은 없다(8번에서 새로 만들어야 함). `DamagedHelmet`·`BoxTextured` 에는 `TANGENT` 속성이 없고 `NormalTangentMirrorTest` 에는 있다(Helmet은 탄젠트 생성 필요, MikkTSpace 등). 오프라인 IBL 도구의 큐브 방향·roughness→LOD 규약은 확인 필요.
- **컴퓨트 셰이더 후보**: BRDF LUT 생성(2D 디스패치 1회)이 위험이 작은 첫 적용 후보다. 강제하지 않고 8번에서 여유가 있을 때 고른다.

### 최신 인수인계 (항상 최신 1건만 덮어써서 유지)

- 권장 착수 순서 5번을 완료했다. 초기화 업로드를 0번 칸의 프레임으로 다뤄 `WaitForGpu()` 를 없애고, 업로드 버퍼는 펜스 값과 함께 `Engine` 의 지연 해제 큐로 넘겨 `Render()` 시작에서 회수한다(해제 루프는 사용자 작성). `Mesh::Create` 는 `Texture::Load` 처럼 `commandList` · `uploadBuffers` 를 받아 `DEFAULT` 버퍼(`COMMON` 생성) · 스테이징 복사 · VB/IB 배리어를 기록한다. 하늘 메시 생성은 커맨드 리스트 `Reset` 뒤로 옮겼다. `COPY_DEST` 시작 상태 경고에서 출발한 암묵 승격·decay 정리와 설계 판단은 `docs/portfolio/materials.md` 에 기록했다.
- RTX 5070 Debug x64에서 기본 디버그 레이어와 임시 GBV 모두 기본 구 격자 · `--scene box` 의 창 닫기 종료 코드 0, `[D3D12 WARNING]` · `[D3D12 ERROR]` 각 0건을 확인했다. 업로드 버퍼는 구 격자 10개 · box 8개이고 종료 시 지연 해제 큐는 0개다. 화면은 4번과 같다(캡처를 눈으로 비교).
- 다음은 권장 착수 순서 6번이다. 패스별 GPU 타임스탬프(`ID3D12QueryHeap`, 펜스 확인 후 리드백)와 `R16G16B16A16_FLOAT` HDR 오프스크린 + 톤 매핑 패스를 구현하고, ImGui 패스별 ms 표시 · 1 초과 값 롤오프 · ImGui 색 유지를 검증한다.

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
- **컴퓨트 셰이더 원칙**: 미리 특정 과제를 강제 할당하지 않는다. 진행 중 사용자가 필요성을 떠올리거나 에이전트가 CPU 병목·비래스터 연산 적소(밉맵 생성, 블룸 블러, 컬링, 파티클 등)를 짚어 합의됐을 때 도입한다.
- **확장과 과설계 금지선**: 1차 동결 전 도중에 떠오르는 아이디어는 `docs/ideas.md` 에만 메모하고 옆길로 새지 않는다. 1차 동결 이후 첫 심화 후보는 높이맵 지형 적응형 테셀레이션 LOD(`CPU 고밀도 VS` 대 `HS/DS`)이며, 관심사에 따라 스켈레탈 애니메이션(직전에 Part 4 17장만 발췌 수강), 컴퓨트 파티클, 스텐실 컷아웃, 평면 반사 클리핑 중 한 번에 하나씩 진행한다. GS는 엔진에 구현하지 않는다. 범용 에디터·기즈모, ECS, 다중 API용 RHI 추상화, 멀티스레드 커맨드 녹화, 초반 프리리스트 할당기·풀 렌더 그래프·커스텀 메모리 할당기·비동기 로딩·DXC/바인드리스/메시 셰이더는 1차 범위에서 제외한다.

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
