#pragma once

struct MotionSettings
{
    float rawPerDegree = 785.0f; // raw value per degree/second 
    float relaxSeconds = 5.0f;   // drift control: how fast sensors are pulled back to the rest pose
    bool jointLimits = true;     
};
