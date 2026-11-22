#include "SensorView.h"

#include "DataPipeline.h"
#include "GyroIntegration.h"
#include "ui/Scene.h"
#include "ui/Theme.h"

#include <imgui.h>
#include <raymath.h>
#include <rlgl.h>

#include <algorithm>
#include <cstdio>

namespace
{
constexpr double RestAfterGapSeconds = 0.5;
constexpr float BoxSpacing = 0.3f;
constexpr float BoxHeight = 1.2f;
constexpr Vector3 BoxSize = {0.16f, 0.09f, 0.04f};
constexpr float AxisLength = 0.14f;
} // namespace

SensorView::SensorView(const GyroRecording& recording)
    : m_sensorIds(recording.sensorIds)
{
    DataPipeline<GyroSample> pipeline(recording.samples);
    pipeline.Apply();

    const int count = static_cast<int>(m_sensorIds.size());
    std::vector<Vector3> latestSpeed(count, Vector3Zero());

    const auto indexFor = [&](const std::string& id) {
        const auto found = std::find(m_sensorIds.begin(), m_sensorIds.end(), id);
        return found == m_sensorIds.end() ? -1 : static_cast<int>(found - m_sensorIds.begin());
    };

    const auto addFrame = [&](double time, const std::vector<Quaternion>& orientations) {
        Frame frame;
        frame.time = static_cast<float>(time);
        frame.joints.reserve(count * ValuesPerSensor);
        for (int sensor = 0; sensor < count; ++sensor)
        {
            frame.joints.push_back(Vector3RotateByQuaternion({1.0f, 0.0f, 0.0f}, orientations[sensor]));
            frame.joints.push_back(Vector3RotateByQuaternion({0.0f, 1.0f, 0.0f}, orientations[sensor]));
            frame.joints.push_back(latestSpeed[sensor]);
        }
        m_track.Add(frame);
    };

    GyroIntegration::Run(
        pipeline.GetData(), count, indexFor,
        [&](int sensor, const GyroSample& sample) { latestSpeed[sensor] = GyroIntegration::DegreesPerSecond(sample); },
        [&](double gapStart, const std::vector<Quaternion>& rest) {
            std::fill(latestSpeed.begin(), latestSpeed.end(), Vector3Zero());
            addFrame(gapStart + RestAfterGapSeconds, rest);
        },
        addFrame);
    m_track.SortByTime();
    m_current = m_track.Sample(0.0f);
}

void SensorView::SetTime(float time)
{
    m_current = m_track.Sample(time);
}

void SensorView::Render()
{
    for (int sensor = 0; sensor < static_cast<int>(m_sensorIds.size()); ++sensor)
    {
        const size_t first = static_cast<size_t>(sensor) * ValuesPerSensor;
        if (first + 1 >= m_current.joints.size())
            return;

        // Interpolated axes are no longer exactly 90 degrees apart, so rebuild a clean set.
        const Vector3 x = Vector3Normalize(m_current.joints[first]);
        const Vector3 z = Vector3Normalize(Vector3CrossProduct(x, m_current.joints[first + 1]));
        const Vector3 y = Vector3CrossProduct(z, x);
        const Vector3 position = BoxPosition(sensor);

        Matrix transform = MatrixIdentity();
        transform.m0 = x.x; transform.m1 = x.y; transform.m2 = x.z;
        transform.m4 = y.x; transform.m5 = y.y; transform.m6 = y.z;
        transform.m8 = z.x; transform.m9 = z.y; transform.m10 = z.z;
        transform.m12 = position.x; transform.m13 = position.y; transform.m14 = position.z;

        Scene::DrawJointShadow(position);

        rlPushMatrix();
        rlMultMatrixf(MatrixToFloat(transform));
        DrawCube(Vector3Zero(), BoxSize.x, BoxSize.y, BoxSize.z, Theme::Bone);
        DrawCubeWires(Vector3Zero(), BoxSize.x, BoxSize.y, BoxSize.z, Theme::GridAxis);
        DrawCylinderEx(Vector3Zero(), {AxisLength, 0.0f, 0.0f}, 0.006f, 0.006f, 6, RED);
        DrawCylinderEx(Vector3Zero(), {0.0f, AxisLength, 0.0f}, 0.006f, 0.006f, 6, GREEN);
        DrawCylinderEx(Vector3Zero(), {0.0f, 0.0f, AxisLength}, 0.006f, 0.006f, 6, BLUE);
        rlPopMatrix();
    }
}

float SensorView::GetDuration() const
{
    return m_track.GetDuration();
}

void SensorView::RenderLabels(Camera camera, float left, float top, float right, float bottom) const
{
    ImDrawList* drawList = ImGui::GetBackgroundDrawList();
    for (int sensor = 0; sensor < static_cast<int>(m_sensorIds.size()); ++sensor)
    {
        const size_t speedIndex = static_cast<size_t>(sensor) * ValuesPerSensor + 2;
        const float speed = speedIndex < m_current.joints.size() ? Vector3Length(m_current.joints[speedIndex]) : 0.0f;

        char speedText[16];
        std::snprintf(speedText, sizeof(speedText), "%.0f\xC2\xB0/s", speed); // e.g. "151°/s"

        const Vector3 above = Vector3Add(BoxPosition(sensor), {0.0f, 0.15f, 0.0f});
        const Vector2 screen = Scene::WorldToScreen(above, camera, left, top, right, bottom);
        const float lineHeight = ImGui::GetTextLineHeight();

        // Two lines, each centred above the box: sensor name, then its rotation speed.
        const char* lines[] = {m_sensorIds[sensor].c_str(), speedText};
        for (int line = 0; line < 2; ++line)
        {
            const float width = ImGui::CalcTextSize(lines[line]).x;
            drawList->AddText({screen.x - width * 0.5f, screen.y - (2 - line) * lineHeight},
                              IM_COL32(220, 225, 235, 255), lines[line]);
        }
    }
}

Vector3 SensorView::BoxPosition(int sensor) const
{
    const float middle = (static_cast<float>(m_sensorIds.size()) - 1.0f) * 0.5f;
    return {(sensor - middle) * BoxSpacing, BoxHeight, 0.0f};
}
