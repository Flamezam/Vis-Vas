#include <raylib.h>
#include <rlImGui.h>

#include "data/CharlesArm.h"
#include "data/CsvGyroLoader.h"
#include "data/SensorView.h"
#include "ui/OrbitCamera.h"
#include "ui/Scene.h"
#include "ui/SidePanel.h"
#include "ui/Theme.h"
#include "ui/TimelineUI.h"
#include "ui/Trails.h"

#include <iostream>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

int main()
{
    GyroRecording recording;
    std::unique_ptr<CharlesArm> arm;
    std::unique_ptr<SensorView> sensorView;
    try
    {
        recording = LoadGyroCsv(std::filesystem::path("data.csv"));
        arm = std::make_unique<CharlesArm>(recording);
        sensorView = std::make_unique<SensorView>(recording);
    }
    catch (const std::exception& error)
    {
        std::cerr << "Failed to prepare data.csv: " << error.what() << '\n';
        return 1;
    }

    Timeline timeline;
    timeline.SetDuration(arm->GetDuration());
    TimelineUI timelineUI(timeline);

    SetConfigFlags(FLAG_WINDOW_RESIZABLE | FLAG_MSAA_4X_HINT);
    InitWindow(1280, 720, "Vas-Vis");
    SetTargetFPS(60);
    rlImGuiSetup(true);
    Theme::ApplyImGuiStyle();

    OrbitCamera camera({0.0f, 1.0f, 0.0f}, 2.8f, 35.0f, 25.0f);
    TrailSettings trails;
    trails.showJoint.assign(CharlesArm::JointCount, false);
    trails.showJoint[CharlesArm::LeftHand] = true;
    trails.showJoint[CharlesArm::RightHand] = true;

    std::vector<std::string> jointNames;
    for (int joint = 0; joint < CharlesArm::JointCount; ++joint)
        jointNames.emplace_back(CharlesArm::JointName(joint));

    const std::string recordingDescription =
        "data.csv (" + std::to_string(recording.sensorIds.size()) + " sensors, " +
        std::to_string(recording.samples.size()) + " samples)";
    ViewMode viewMode = ViewMode::Skeleton;
    SidePanel sidePanel(timeline, viewMode, trails, camera, std::move(jointNames), recordingDescription);

    while (!WindowShouldClose())
    {
        timeline.Update(GetFrameTime());
        arm->SetTime(timeline.GetTime());
        sensorView->SetTime(timeline.GetTime());
        camera.Update();

        // The 3D view is centred in the free area right of the side panel and above the timeline.
        const float viewLeft = SidePanel::Width;
        const float viewRight = static_cast<float>(GetScreenWidth());
        const float viewBottom = static_cast<float>(GetScreenHeight()) - TimelineUI::Height;

        BeginDrawing();
        ClearBackground(Theme::BackgroundBottom);
        Scene::DrawBackground();

        BeginMode3D(camera.Get());
        Scene::CenterViewIn(viewLeft, 0.0f, viewRight, viewBottom);
        Scene::DrawFloorGrid();
        if (viewMode == ViewMode::Skeleton)
        {
            DrawTrails(arm->GetTrack(), timeline.GetTime(), trails, CharlesArm::JointColor);
            arm->Render();
        }
        else
        {
            sensorView->Render();
        }
        EndMode3D();

        rlImGuiBegin();
        if (viewMode == ViewMode::Sensors)
            sensorView->RenderLabels(camera.Get(), viewLeft, 0.0f, viewRight, viewBottom);
        sidePanel.Render();
        timelineUI.Render();
        rlImGuiEnd();
        EndDrawing();
    }

    rlImGuiShutdown();
    CloseWindow();
    return 0;
}
