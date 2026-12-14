// 프로그램 진입점이다. 엔진을 하나 만들어 초기화하고 메시지 루프를 돌린다.

#include <exception>
#include <iostream>
#include <string_view>

#include "Engine.h"

namespace {

// 시작 인자(--scene grid|box|mirror|helmet)로 초기 장면을 고른다.
bool ParseSceneKind(int argc, char *argv[], SceneKind &sceneKind) {
    sceneKind = SceneKind::SphereGrid;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg = argv[i];
        if (arg == "--scene" && i + 1 < argc) {
            const std::string_view value = argv[++i];
            if (value == "grid") {
                sceneKind = SceneKind::SphereGrid;
                continue;
            }
            if (value == "box") {
                sceneKind = SceneKind::BoxTextured;
                continue;
            }
            if (value == "mirror") {
                sceneKind = SceneKind::NormalTangentMirrorTest;
                continue;
            }
            if (value == "helmet") {
                sceneKind = SceneKind::DamagedHelmet;
                continue;
            }
        }
        std::cerr << "Usage: ComputerGraphicsDX12 "
                     "[--scene grid|box|mirror|helmet]"
                  << std::endl;
        return false;
    }
    return true;
}

} // namespace

int main(int argc, char *argv[]) {
    SceneKind sceneKind = SceneKind::SphereGrid;
    if (!ParseSceneKind(argc, argv, sceneKind))
        return -1;

    // DirectXTex가 PNG, JPG를 읽을 때 쓰는 WIC는 COM이 초기화돼 있어야 한다.
    if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) {
        std::cerr << "Error: CoInitializeEx failed" << std::endl;
        return -1;
    }

    int exitCode = -1;
    try {
        Engine engine;
        engine.Initialize(sceneKind);
        exitCode = engine.Run();
    } catch (const std::exception &error) {
        std::cerr << "Error: " << error.what() << std::endl;
    }

    // 엔진이 COM 객체를 모두 놓은 뒤에 정리한다.
    CoUninitialize();
    return exitCode;
}
