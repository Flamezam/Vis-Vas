#include "CharlesArm.h"

#include "DataPipeline.h"
#include "ui/Scene.h"
#include "ui/Theme.h"

#include <raymath.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
#include <string>
#include <vector>

namespace
{
struct SensorBinding
{
    const char* id;
    CharlesArm::Segment segment;
};

constexpr SensorBinding SensorMap[] = {
    {"0D", CharlesArm::LeftHandSegment}, {"1D", CharlesArm::LeftForearm},
    {"2D", CharlesArm::LeftUpperArm},    {"3D", CharlesArm::Torso},
    {"5D", CharlesArm::RightUpperArm},   {"6D", CharlesArm::RightForearm},
    {"7D", CharlesArm::RightHandSegment},
};

constexpr double GyroScale = 1000.0;       
constexpr double GapSeconds = 1.0;         
constexpr double RestAfterGapSeconds = 0.5; 
constexpr double MaxSensorStep = 0.25;     
constexpr float RelaxSeconds = 5.0f;       

// Body measurements in metres. The speaker faces +z, their left is +x.
constexpr Vector3 PelvisPosition = {0.0f, 1.0f, 0.0f};
constexpr float SpineLength = 0.45f;
constexpr float ShoulderHalfWidth = 0.18f;
constexpr float UpperArmLength = 0.30f;
constexpr float ForearmLength = 0.26f;
constexpr float HandLength = 0.10f;

int SegmentForSensor(const std::string& id)
{
    for (const SensorBinding& binding : SensorMap)
    {
        if (id == binding.id)
            return binding.segment;
    }
    return -1;
}
} // namespace

CharlesArm::CharlesArm(const GyroRecording& recording)
{
    PreCompute(recording);
}

void CharlesArm::SetTime(float time)
{
    m_current = m_track.Sample(time);
}

void CharlesArm::Render()
{
    if (m_current.joints.size() < JointCount)
        return;

    const std::vector<Vector3>& joints = m_current.joints;

    const Vector3 spineUp = Vector3Normalize(Vector3Subtract(joints[Chest], joints[Pelvis]));
    const Vector3 head = Vector3Add(joints[Chest], Vector3Scale(spineUp, 0.2f));
    Scene::DrawBoneShadow(joints[Pelvis], joints[Chest]);
    Scene::DrawBoneShadow(joints[LeftShoulder], joints[RightShoulder]);
    Scene::DrawBone(joints[Pelvis], joints[Chest]);
    Scene::DrawBone(joints[LeftShoulder], joints[RightShoulder]);
    Scene::DrawJoint(head, Theme::Bone, 0.09f);
    Scene::DrawJoint(joints[Chest], JointColor(Chest));
    Scene::DrawJoint(joints[Pelvis], JointColor(Pelvis));

    DrawArm(LeftShoulder, LeftElbow, LeftWrist, LeftHand);
    DrawArm(RightShoulder, RightElbow, RightWrist, RightHand);
}

float CharlesArm::GetDuration() const
{
    return m_track.GetDuration();
}

const char* CharlesArm::JointName(int joint)
{
    static constexpr const char* names[JointCount] = {
        "Left hand", "Right hand", "Left wrist", "Right wrist",
        "Left elbow", "Right elbow", "Left shoulder", "Right shoulder",
        "Chest", "Pelvis"
    };
    return names[joint];
}

Color CharlesArm::JointColor(int joint)
{
    static constexpr Color colors[JointCount] = {
        BLUE, BLUE, GREEN, GREEN, RED, RED, ORANGE, ORANGE, GRAY, GRAY
    };
    return colors[joint];
}

void CharlesArm::PreCompute(const GyroRecording& recording)
{
    DataPipeline<GyroSample> pipeline(recording.samples);
    pipeline.Apply();
    const std::vector<GyroSample>& samples = pipeline.GetData();

    for (const SensorBinding& binding : SensorMap)
    {
        if (std::find(recording.sensorIds.begin(), recording.sensorIds.end(), binding.id) == recording.sensorIds.end())
            throw std::runtime_error(std::string("CSV recording is missing required sensor ") + binding.id);
    }

    Orientations orientations;
    orientations.fill(QuaternionIdentity());
    std::array<double, SegmentCount> lastSampleTime;
    lastSampleTime.fill(-1.0);

    double previousTime = samples.front().timestampMs / 1000.0;

    size_t index = 0;
    while (index < samples.size())
    {
        const double time = samples[index].timestampMs / 1000.0;

        if (time - previousTime > GapSeconds)
        {
            // The vest stopped sending, so we don't know how the speaker moved in between.
            // Go back to the rest pose shortly after the data stops and wait there until it continues.
            orientations.fill(QuaternionIdentity());
            lastSampleTime.fill(-1.0);

            Frame rest;
            rest.time = static_cast<float>(previousTime + RestAfterGapSeconds);
            rest.joints.resize(JointCount);
            BuildJoints(rest.joints, orientations);
            m_track.Add(rest);
        }
        previousTime = time;

        for (; index < samples.size() && samples[index].timestampMs / 1000.0 == time; ++index)
        {
            const GyroSample& sample = samples[index];
            const int segment = SegmentForSensor(sample.sensorId);
            if (segment < 0)
                continue;

            double& last = lastSampleTime[segment];
            const double dt = last < 0.0 ? 0.0 : std::min(time - last, MaxSensorStep);
            last = time;
            if (dt <= 0.0)
                continue;

            Quaternion& orientation = orientations[segment];

            // 1. Turn by (rotation speed * time).
            const Vector3 omega = {static_cast<float>(sample.x / GyroScale * DEG2RAD),
                                   static_cast<float>(sample.y / GyroScale * DEG2RAD),
                                   static_cast<float>(sample.z / GyroScale * DEG2RAD)}; // radians per second
            const float angle = Vector3Length(omega) * static_cast<float>(dt);
            if (angle > 0.0f)
            {
                const Quaternion turn = QuaternionFromAxisAngle(Vector3Normalize(omega), angle);
                orientation = QuaternionNormalize(QuaternionMultiply(orientation, turn));
            }

            // Drift control
            const float relax = 1.0f - std::exp(-static_cast<float>(dt) / RelaxSeconds);
            orientation = QuaternionSlerp(orientation, QuaternionIdentity(), relax);
        }

        Frame frame;
        frame.time = static_cast<float>(time);
        frame.joints.resize(JointCount);
        BuildJoints(frame.joints, orientations);
        m_track.Add(frame);
    }
    m_track.SortByTime();
    m_current = m_track.Sample(0.0f);
}

void CharlesArm::BuildJoints(std::vector<Vector3>& joints, const Orientations& orientations)
{
    const auto place = [&](Vector3 from, int segment, Vector3 restDirection, float length) {
        const Vector3 direction = Vector3RotateByQuaternion(Vector3Normalize(restDirection), orientations[segment]);
        return Vector3Add(from, Vector3Scale(direction, length));
    };

    joints[Pelvis] = PelvisPosition;
    joints[Chest] = place(joints[Pelvis], Torso, {0.0f, 1.0f, 0.0f}, SpineLength);
    joints[LeftShoulder] = place(joints[Chest], Torso, {1.0f, 0.0f, 0.0f}, ShoulderHalfWidth);
    joints[RightShoulder] = place(joints[Chest], Torso, {-1.0f, 0.0f, 0.0f}, ShoulderHalfWidth);

    // Arms hang down at rest, slightly away from the body.
    joints[LeftElbow] = place(joints[LeftShoulder], LeftUpperArm, {0.15f, -1.0f, 0.0f}, UpperArmLength);
    joints[LeftWrist] = place(joints[LeftElbow], LeftForearm, {0.05f, -1.0f, 0.0f}, ForearmLength);
    joints[LeftHand] = place(joints[LeftWrist], LeftHandSegment, {0.0f, -1.0f, 0.0f}, HandLength);

    joints[RightElbow] = place(joints[RightShoulder], RightUpperArm, {-0.15f, -1.0f, 0.0f}, UpperArmLength);
    joints[RightWrist] = place(joints[RightElbow], RightForearm, {-0.05f, -1.0f, 0.0f}, ForearmLength);
    joints[RightHand] = place(joints[RightWrist], RightHandSegment, {0.0f, -1.0f, 0.0f}, HandLength);
}

void CharlesArm::DrawArm(int shoulder, int elbow, int wrist, int hand) const
{
    const Vector3& shoulderPosition = m_current.joints[shoulder];
    const Vector3& elbowPosition = m_current.joints[elbow];
    const Vector3& wristPosition = m_current.joints[wrist];
    const Vector3& handPosition = m_current.joints[hand];

    Scene::DrawBoneShadow(shoulderPosition, elbowPosition);
    Scene::DrawBoneShadow(elbowPosition, wristPosition);
    Scene::DrawBoneShadow(wristPosition, handPosition);
    Scene::DrawJointShadow(shoulderPosition);
    Scene::DrawJointShadow(elbowPosition);
    Scene::DrawJointShadow(wristPosition);
    Scene::DrawJointShadow(handPosition);
    Scene::DrawBone(shoulderPosition, elbowPosition);
    Scene::DrawBone(elbowPosition, wristPosition);
    Scene::DrawBone(wristPosition, handPosition);
    Scene::DrawJoint(shoulderPosition, JointColor(shoulder));
    Scene::DrawJoint(elbowPosition, JointColor(elbow));
    Scene::DrawJoint(wristPosition, JointColor(wrist));
    Scene::DrawJoint(handPosition, JointColor(hand));
}
