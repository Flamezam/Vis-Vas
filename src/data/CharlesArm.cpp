#include "CharlesArm.h"

#include "DataPipeline.h"
#include "GyroIntegration.h"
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
// How a sensor is strapped on
struct Mount
{
    Vector3 sideways;
    Vector3 up;
    Vector3 forward;
};

constexpr Vector3 X = {1.0f, 0.0f, 0.0f}, NegX = {-1.0f, 0.0f, 0.0f};
constexpr Vector3 Y = {0.0f, 1.0f, 0.0f}, NegY = {0.0f, -1.0f, 0.0f};
constexpr Vector3 Z = {0.0f, 0.0f, 1.0f}, NegZ = {0.0f, 0.0f, -1.0f};
constexpr Mount Upright = {X, Y, Z};

struct SensorBinding
{
    const char* id;
    CharlesArm::Segment segment;
    Mount mount;
};


constexpr SensorBinding SensorMap[] = {
    {"0D", CharlesArm::LeftHandSegment, {NegY, Z, NegX}},
    {"1D", CharlesArm::LeftForearm, {NegZ, NegY, NegX}},
    {"2D", CharlesArm::LeftUpperArm, {Y, NegZ, NegX}},
    {"3D", CharlesArm::Torso, Upright},
    {"5D", CharlesArm::RightUpperArm, {NegZ, NegX, Y}},
    {"6D", CharlesArm::RightForearm, {Y, NegZ, NegX}},
    {"7D", CharlesArm::RightHandSegment, {NegY, Z, NegX}},
};

// Turns a sensor's own orientation into the orientation of the body part it is strapped to.
Quaternion MountRotation(const Mount& mount)
{
    const Matrix sensorToBody = {mount.sideways.x, mount.sideways.y, mount.sideways.z, 0.0f,
                                 mount.up.x,       mount.up.y,       mount.up.z,       0.0f,
                                 mount.forward.x,  mount.forward.y,  mount.forward.z,  0.0f,
                                 0.0f,             0.0f,             0.0f,             1.0f};
    return QuaternionFromMatrix(sensorToBody);
}

constexpr double RestAfterGapSeconds = 0.5;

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

    Orientations mounts(SegmentCount, QuaternionIdentity());
    for (const SensorBinding& binding : SensorMap)
        mounts[binding.segment] = MountRotation(binding.mount);

    const auto addFrame = [&](double time, const Orientations& sensorOrientations) {
        // The gyro turns in its own axes; seen from the body that is mount * turn * mount^-1.
        Orientations bodyOrientations(SegmentCount);
        for (int segment = 0; segment < SegmentCount; ++segment)
            bodyOrientations[segment] = QuaternionMultiply(
                QuaternionMultiply(mounts[segment], sensorOrientations[segment]), QuaternionInvert(mounts[segment]));

        Frame frame;
        frame.time = static_cast<float>(time);
        frame.joints.resize(JointCount);
        BuildJoints(frame.joints, bodyOrientations);
        m_track.Add(frame);
    };

    GyroIntegration::Run(
        samples, SegmentCount, SegmentForSensor, [](int, const GyroSample&) {},
        // Go back to the rest pose shortly after the data stops and wait there until it continues.
        [&](double gapStart, const Orientations& rest) { addFrame(gapStart + RestAfterGapSeconds, rest); },
        addFrame);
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
