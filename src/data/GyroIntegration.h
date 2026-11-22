#pragma once

#include "CsvGyroLoader.h"

#include <raylib.h>
#include <raymath.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

/*
Turns gyro samples (rotation speed) into orientations by adding up speed * time.
Shared by CharlesArm (skeleton) and SensorView (raw sensors), so both show the same motion.
*/
namespace GyroIntegration
{
constexpr double GyroScale = 1000.0;   // raw value -> degrees per second (millidegrees per second)
constexpr double GapSeconds = 1.0;     // a jump in time bigger than this = vest stopped sending
constexpr double MaxSensorStep = 0.25; // never integrate over a longer time (missed samples)
constexpr float RelaxSeconds = 5.0f;   // drift control: pull back towards the rest pose

inline Vector3 DegreesPerSecond(const GyroSample& sample)
{
    return {static_cast<float>(sample.x / GyroScale), static_cast<float>(sample.y / GyroScale),
            static_cast<float>(sample.z / GyroScale)};
}


template <typename IndexFor, typename OnSample, typename OnGap, typename OnMoment>
void Run(const std::vector<GyroSample>& samples, std::size_t count, IndexFor indexFor, OnSample onSample, OnGap onGap,
         OnMoment onMoment)
{
    std::vector<Quaternion> orientations(count, QuaternionIdentity());
    std::vector<double> lastSampleTime(count, -1.0);
    if (samples.empty())
        return;

    double previousTime = samples.front().timestampMs / 1000.0;

    std::size_t index = 0;
    while (index < samples.size())
    {
        const double time = samples[index].timestampMs / 1000.0;

        if (time - previousTime > GapSeconds)
        {
            // We don't know how the speaker moved while nothing was sent, so start again from rest.
            std::fill(orientations.begin(), orientations.end(), QuaternionIdentity());
            std::fill(lastSampleTime.begin(), lastSampleTime.end(), -1.0);
            onGap(previousTime, orientations);
        }
        previousTime = time;

        for (; index < samples.size() && samples[index].timestampMs / 1000.0 == time; ++index)
        {
            const GyroSample& sample = samples[index];
            const int target = indexFor(sample.sensorId);
            if (target < 0)
                continue;

            double& last = lastSampleTime[target];
            const double dt = last < 0.0 ? 0.0 : std::min(time - last, MaxSensorStep);
            last = time;
            onSample(target, sample);
            if (dt <= 0.0)
                continue;

            Quaternion& orientation = orientations[target];

            // 1. Turn by (rotation speed * time). The gyro measures in its own frame,
            //    so the small turn is multiplied on the right.
            const Vector3 omega = Vector3Scale(DegreesPerSecond(sample), DEG2RAD); // radians per second
            const float angle = Vector3Length(omega) * static_cast<float>(dt);
            if (angle > 0.0f)
            {
                const Quaternion turn = QuaternionFromAxisAngle(Vector3Normalize(omega), angle);
                orientation = QuaternionNormalize(QuaternionMultiply(orientation, turn));
            }

            // 2. Drift control: adding up gyro values slowly drifts, so pull a little back to the rest pose.
            const float relax = 1.0f - std::exp(-static_cast<float>(dt) / RelaxSeconds);
            orientation = QuaternionSlerp(orientation, QuaternionIdentity(), relax);
        }

        onMoment(time, orientations);
    }
}
} // namespace GyroIntegration
