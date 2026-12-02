#include "CharlesArm.h"

#include "DataPipeline.h"
#include "GyroIntegration.h"
#include "ui/Scene.h"
#include "ui/Theme.h"

#include <raymath.h>

#include <algorithm>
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
    {"0D", CharlesArm::LeftHandSegment, {NegZ, NegY, NegX}},
    {"1D", CharlesArm::LeftForearm, {NegZ, NegY, NegX}},
    {"2D", CharlesArm::LeftUpperArm, Upright},
    {"3D", CharlesArm::Torso, Upright},
    {"5D", CharlesArm::RightUpperArm, {NegX, NegY, Z}},
    {"6D", CharlesArm::RightForearm, {NegX, Y, NegZ}},
    {"7D", CharlesArm::RightHandSegment, {NegX, NegZ, NegY}},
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

// Body measurements in metres. 
constexpr Vector3 PelvisPosition = {0.0f, 1.0f, 0.0f};
constexpr float SpineLength = 0.45f;
constexpr float ShoulderHalfWidth = 0.18f;
constexpr float UpperArmLength = 0.30f;
constexpr float ForearmLength = 0.26f;
constexpr float HandLength = 0.08f; // wrist to knuckles

// Joint limits in degrees. Gyro-only data drifts, so without them the arm can end up in poses
// no human can make.
constexpr float ElbowMaxBend = 145.0f;
constexpr float WristMaxFlex = 80.0f;      // towards the palm
constexpr float WristMaxExtend = 70.0f;    // towards the back of the hand
constexpr float WristMaxThumbSide = 25.0f;
constexpr float WristMaxPinkySide = 35.0f;
constexpr float TorsoMaxLean = 15.0f;      // forwards, backwards or sideways, for someone standing and talking
constexpr float TorsoMaxTwist = 45.0f;     // turning around the spine

// v without its part along axis, as a unit vector.
Vector3 Flatten(Vector3 v, Vector3 axis)
{
    return Vector3Normalize(Vector3Subtract(v, Vector3Scale(axis, Vector3DotProduct(v, axis))));
}

// Angle of v away from the main direction, measured towards side.
float AngleTowards(Vector3 v, Vector3 main, Vector3 side)
{
    return std::atan2(Vector3DotProduct(v, side), Vector3DotProduct(v, main)) * RAD2DEG;
}

// Keeps the torso of a standing speaker upright.
Quaternion LimitTorso(Quaternion turn)
{
    Quaternion twist = {0.0f, turn.y, 0.0f, turn.w};
    if (std::sqrt(twist.y * twist.y + twist.w * twist.w) < 1e-6f)
        twist = QuaternionIdentity(); 
    twist = QuaternionNormalize(twist);
    const Quaternion lean = QuaternionMultiply(turn, QuaternionInvert(twist));

    float twistAngle = 2.0f * std::atan2(twist.y, twist.w);
    if (twistAngle > PI)
        twistAngle -= 2.0f * PI;
    if (twistAngle < -PI)
        twistAngle += 2.0f * PI;
    twistAngle = std::clamp(twistAngle, -TorsoMaxTwist * DEG2RAD, TorsoMaxTwist * DEG2RAD);

    Vector3 leanAxis = {1.0f, 0.0f, 0.0f};
    float leanAngle = 0.0f;
    QuaternionToAxisAngle(lean, &leanAxis, &leanAngle);
    if (leanAngle > PI)
    {
        leanAngle = 2.0f * PI - leanAngle;
        leanAxis = Vector3Negate(leanAxis);
    }
    leanAngle = std::min(leanAngle, TorsoMaxLean * DEG2RAD);

    return QuaternionMultiply(QuaternionFromAxisAngle(leanAxis, leanAngle),
                              QuaternionFromAxisAngle({0.0f, 1.0f, 0.0f}, twistAngle));
}

int SegmentForSensor(const std::string& id)
{
    for (const SensorBinding& binding : SensorMap)
    {
        if (id == binding.id)
            return binding.segment;
    }
    return -1;
}
}

CharlesArm::CharlesArm(const GyroRecording& recording, const MotionSettings& settings)
{
    PreCompute(recording, settings);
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

    // Simple face (two eyes and a nose) on the front of the head. 
    const Vector3 toLeft = Vector3Normalize(Vector3Subtract(joints[LeftShoulder], joints[RightShoulder]));
    const Vector3 forward = Vector3CrossProduct(toLeft, spineUp);
    const auto onFace = [&](float sideways, float up, float out) {
        return Vector3Add(head, Vector3Add(Vector3Scale(toLeft, sideways),
                                           Vector3Add(Vector3Scale(spineUp, up), Vector3Scale(forward, out))));
    };
    Scene::DrawJoint(onFace(0.032f, 0.02f, 0.078f), Theme::BackgroundBottom, 0.013f);
    Scene::DrawJoint(onFace(-0.032f, 0.02f, 0.078f), Theme::BackgroundBottom, 0.013f);
    Scene::DrawJoint(onFace(0.0f, -0.015f, 0.088f), Theme::GridAxis, 0.012f);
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

void CharlesArm::PreCompute(const GyroRecording& recording, const MotionSettings& settings)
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
        // The gyro turns in its own axes;  seen from the body that is mount * turn * mount^-1.
        Orientations bodyOrientations(SegmentCount);
        for (int segment = 0; segment < SegmentCount; ++segment)
            bodyOrientations[segment] = QuaternionMultiply(
                QuaternionMultiply(mounts[segment], sensorOrientations[segment]), QuaternionInvert(mounts[segment]));

        Frame frame;
        frame.time = static_cast<float>(time);
        frame.joints.resize(JointCount);
        BuildJoints(frame.joints, bodyOrientations, settings.jointLimits);
        m_track.Add(frame);
    };

    GyroIntegration::Run(
        samples, settings, SegmentCount, SegmentForSensor,
        // Go back to the rest pose shortly after the data stops and wait there until it continues.
        [&](double gapStart, const Orientations& rest) { addFrame(gapStart + RestAfterGapSeconds, rest); },
        addFrame);
    m_track.SortByTime();
    m_current = m_track.Sample(0.0f);
}

void CharlesArm::BuildJoints(std::vector<Vector3>& joints, const Orientations& orientations, bool jointLimits)
{
    const Quaternion torsoTurn = jointLimits ? LimitTorso(orientations[Torso]) : orientations[Torso];
    const auto placeOnTorso = [&](Vector3 from, Vector3 restDirection, float length) {
        return Vector3Add(from, Vector3Scale(Vector3RotateByQuaternion(restDirection, torsoTurn), length));
    };

    joints[Pelvis] = PelvisPosition;
    joints[Chest] = placeOnTorso(joints[Pelvis], {0.0f, 1.0f, 0.0f}, SpineLength);
    joints[LeftShoulder] = placeOnTorso(joints[Chest], {1.0f, 0.0f, 0.0f}, ShoulderHalfWidth);
    joints[RightShoulder] = placeOnTorso(joints[Chest], {-1.0f, 0.0f, 0.0f}, ShoulderHalfWidth);

    const auto buildArm = [&](float side, int shoulder, int elbow, int wrist, int hand, int upperArm, int forearm,
                              int handSegment) {
        // Shoulder: a ball joint, the upper arm goes where its sensor says.
        const Quaternion& upperTurn = orientations[upperArm];
        const Vector3 upper = Vector3RotateByQuaternion(Vector3Normalize({0.15f * side, -1.0f, 0.0f}), upperTurn);
        joints[elbow] = Vector3Add(joints[shoulder], Vector3Scale(upper, UpperArmLength));

        // Elbow: a hinge fixed to the upper arm (its own sideways axis), so it follows the upper arm's twist.
        // The forearm sensor only decides how far it bends
        const Vector3 hinge = Flatten(Vector3RotateByQuaternion({1.0f, 0.0f, 0.0f}, upperTurn), upper);
        const Vector3 front = Vector3CrossProduct(upper, hinge);
        const Vector3 rawFore = Vector3RotateByQuaternion(Vector3Normalize({0.05f * side, -1.0f, 0.0f}), orientations[forearm]);
        const Vector3 rawHand = Vector3RotateByQuaternion({0.0f, -1.0f, 0.0f}, orientations[handSegment]);
        if (!jointLimits)
        {
            // Every bone exactly where its own sensor says, impossible poses included.
            joints[wrist] = Vector3Add(joints[elbow], Vector3Scale(rawFore, ForearmLength));
            joints[hand] = Vector3Add(joints[wrist], Vector3Scale(rawHand, HandLength));
            return;
        }

        const float bend = std::clamp(AngleTowards(rawFore, upper, front), 0.0f, ElbowMaxBend) * DEG2RAD;
        const Vector3 fore = Vector3Add(Vector3Scale(upper, std::cos(bend)), Vector3Scale(front, std::sin(bend)));
        joints[wrist] = Vector3Add(joints[elbow], Vector3Scale(fore, ForearmLength));

        // Wrist: turn the forearm sensor's frame onto the corrected forearm, then limit how far the hand bends
        // towards the palm / back of the hand and towards the thumb / little finger.
        const Quaternion foreTurn = QuaternionMultiply(QuaternionFromVector3ToVector3(rawFore, fore), orientations[forearm]);
        const Vector3 palm = Flatten(Vector3RotateByQuaternion({-side, 0.0f, 0.0f}, foreTurn), fore);
        const Vector3 thumb = Vector3Scale(Vector3CrossProduct(palm, fore), side);
        const float flex = std::clamp(AngleTowards(rawHand, fore, palm), -WristMaxExtend, WristMaxFlex) * DEG2RAD;
        const float sideways = std::clamp(AngleTowards(rawHand, fore, thumb), -WristMaxPinkySide, WristMaxThumbSide) * DEG2RAD;
        const Vector3 handDirection = Vector3Normalize(
            Vector3Add(fore, Vector3Add(Vector3Scale(palm, std::tan(flex)), Vector3Scale(thumb, std::tan(sideways)))));
        joints[hand] = Vector3Add(joints[wrist], Vector3Scale(handDirection, HandLength));
    };

    buildArm(1.0f, LeftShoulder, LeftElbow, LeftWrist, LeftHand, LeftUpperArm, LeftForearm, LeftHandSegment);
    buildArm(-1.0f, RightShoulder, RightElbow, RightWrist, RightHand, RightUpperArm, RightForearm, RightHandSegment);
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
    Scene::DrawBone(wristPosition, handPosition, 0.011f); 
    Scene::DrawJoint(shoulderPosition, JointColor(shoulder));
    Scene::DrawJoint(elbowPosition, JointColor(elbow));
    Scene::DrawJoint(wristPosition, JointColor(wrist), 0.025f);
    Scene::DrawJoint(handPosition, JointColor(hand), 0.018f);
}
