#pragma once

#include "CsvGyroLoader.h"
#include "Playback.h"

#include <raylib.h>

#include <string>
#include <vector>

class SensorView : public TimedObject
{
public:
    explicit SensorView(const GyroRecording& recording);

    void SetTime(float time) override;
    void Render() override;
    float GetDuration() const override;

    // Sensor names and rotation speeds next to the boxes.
    void RenderLabels(Camera camera, float left, float top, float right, float bottom) const;

private:
    // Per sensor the Frame holds 3 vectors: x axis, y axis, rotation speed (deg/s).
    static constexpr int ValuesPerSensor = 3;

    Vector3 BoxPosition(int sensor) const;

    std::vector<std::string> m_sensorIds;
    FrameTrack m_track;
    Frame m_current;
};
