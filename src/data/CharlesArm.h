#pragma once

#include "CsvGyroLoader.h"
#include "MotionSettings.h"
#include "Playback.h"

#include <raylib.h>

#include <vector>

/*
   0D hand - 1D forearm - 2D upper arm - 3D/4D torso - 5D upper arm - 6D forearm - 7D hand
   '-------------- left arm ----------'               '------------- right arm -------------'
*/
class CharlesArm : public TimedObject
{
public:
    enum Joint
    {
        LeftHand,
        RightHand,
        LeftWrist,
        RightWrist,
        LeftElbow,
        RightElbow,
        LeftShoulder,
        RightShoulder,
        Chest,
        Pelvis,
        JointCount
    };

    // Body parts that carry a sensor. Each one turns with its own sensor.
    enum Segment
    {
        Torso,
        LeftUpperArm,
        LeftForearm,
        LeftHandSegment,
        RightUpperArm,
        RightForearm,
        RightHandSegment,
        SegmentCount
    };

    CharlesArm(const GyroRecording& recording, const MotionSettings& settings);

    void SetTime(float time) override;
    void Render() override;
    float GetDuration() const override;

    const FrameTrack& GetTrack() const { return m_track; }

    static const char* JointName(int joint);
    static Color JointColor(int joint);

private:
    using Orientations = std::vector<Quaternion>; // one per Segment

    void PreCompute(const GyroRecording& recording, const MotionSettings& settings);
    void DrawArm(int shoulder, int elbow, int wrist, int hand) const;
    static void BuildJoints(std::vector<Vector3>& joints, const Orientations& orientations, bool jointLimits);

    FrameTrack m_track;
    Frame m_current;
};
