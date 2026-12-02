# Sensor Data: What We Found and Changed

The Charles Vest csv recording came without documentation. Nobody could tell us where each sensor sits, what the numbers mean, or what unit they're in. So the first version was built on guesses. It worked, but the movement often looked wrong: too fast, or in poses a person can't make.

We checked each guess against the data. This is what we found, and what we changed because of it.

---

## 1. What's in the file

Each row is: **time (ms) ; second timestamp ; sensor name (0D–7D) ; x ; y ; z**.

- It's **gyroscope data only**: how fast each sensor turns, about 14 times per second. We tested for accelerometer data and found none in this export.
- Values below about 700 are always `0`. The sensor ignores very small movements (a dead zone).
- `TEMP` rows never change, so we skip them.

---

## 2. Where the sensors sit

Sensors on neighbouring body parts should move at the same moments, because moving one part drags the next one along. So we compared every pair of sensors: **1.00** means they always move together, **0.00** means they're unrelated.

| Pair | Score | Meaning |
|---|---|---|
| 0D – 1D | **0.92** | Next to each other on one arm |
| 6D – 7D | **0.90** | Next to each other on the other arm |
| 3D – 4D | **0.88** | On the same rigid part (the torso) |
| 1D – 2D | 0.69 | 2D continues the first arm |
| 5D – 6D | 0.56 | 5D continues the second arm |
| 0D – 3D | 0.02 | Hand and torso barely affect each other |

We also checked how fast each sensor turns on average:

| 7D | 6D | 0D | 5D | 1D | 2D | 4D | 3D |
|---|---|---|---|---|---|---|---|
| 139 °/s | 96 °/s | 62 °/s | 47 °/s | 43 °/s | 25 °/s | 13 °/s | 12 °/s |

The hands move the most and the torso the least, just like a real person talking. Together, this gives a **chain along the body**:

```
0D hand – 1D forearm – 2D upper arm – 3D/4D torso – 5D upper arm – 6D forearm – 7D hand
```

The first version had the two busiest sensors (6D, 7D) on the **shoulders**, and put 0D and 1D on different hands, even though they move together the most.

**Not proven:** which arm is left and which is right. We assume 5D–7D is the right arm, because it moves more.

**Why 4D isn't used:** 3D and 4D move together and at almost the same speed, so they sit on the same torso. Using both would turn the torso twice as far, so only 3D moves it.

---

## 3. How rotation is calculated

**Three angles → quaternions.** The first version kept separate x, y and z angles and added each reading to them. In 3D, though, the *order* of turns matters. Take an arm hanging down that turns +90° around x, +90° around y, −90° around x, then −90° around y:

- **Adding the angles** says it's back where it started.
- **In reality** it points straight out to the side, 120° away.

Small errors like this pile up over a whole speech. We now store each orientation as a **quaternion**, which applies every turn in the right order. Game engines and drones work the same way.

**No double counting.** The first version added angles down the arm (wrist = shoulder + elbow + wrist). But a forearm sensor already feels the upper arm moving, so that counted the movement twice. Now each body part uses **only its own sensor**.

**Unit.** The CSV values have decimals and go up to 490 120, so they're already converted from raw chip readings. We tried three divisors:

| Divide by | Fastest reading | Looked like |
|---|---|---|
| 393 (first version) | ~1 250 °/s | Far too fast for someone talking |
| **785 (chosen)** | ~625 °/s | Natural gestures |
| 1000 | ~490 °/s | A bit too calm |

**Strapping.** A sensor strapped on sideways turns a twist into a swing. We searched all the ways each sensor could be strapped on, and kept the one that gives the most human poses. That's the mounting table in `CharlesArm.cpp`.

---

## 4. Gaps in the recording

The recording has two long breaks with no data:

| Data | No data |
|---|---|
| 0 – 58.7 s | ~200 s |
| 259.0 – 260.9 s | ~113 s |
| 373.8 – 464.9 s | — |

A pose is calculated as *speed × time since the last reading*. Across a 200-second gap, 50 °/s becomes one jump of 10 000°. The first version didn't handle this.

Now, if more than **1 second** passes with no data, the figure goes back to a **rest pose** and waits. A single step is also never longer than **0.25 s**.

---

## 5. Keeping it human: drift and joint limits

**Drift.** Every gyro reading has a tiny error, and the errors add up. So the pose is gently **pulled back toward rest** (over about 5 s). Quick gestures still come through, while slow drift fades away.

**Joint limits.** Even with the best strapping, the right elbow bent **backwards** in 17% of the frames, and **sideways** out of its hinge in 32%. So we added limits based on the human body:

| Joint | Limit |
|---|---|
| Elbow | Bends one way only, 0–145° |
| Wrist | 80° toward the palm, 70° back, 25°/35° to the sides |
| Torso | Leans at most 15°, twists at most 45° |

These replace the first version's fixed per-axis limits.

---

## 6. The body

The first version had only two arms, so the torso sensor did nothing visible. We added a **pelvis** (fixed at the hips), a **spine**, a **chest** that the shoulders hang from, and a **head with a face**. Now when the torso leans, both arms come along, and you can see which way the figure is facing.

---

## 7. Summary

| | First version | Now |
|---|---|---|
| Sensor order | Left/right alternating, 6D/7D on the shoulders | Chain from hand to hand |
| Torso sensor | — | 3D only (4D is on the same rigid part) |
| Rotation | Three angles added up | Quaternions |
| Arm | Angles added down the arm | Each part uses its own sensor |
| Unit | ÷ 393 | ÷ 785 |
| Strapping | Assumed straight | Mounting table |
| Gaps | Not handled | Rest pose; steps capped at 0.25 s |
| Realism | Per-axis limits | Drift pull-back + joint limits |
| Body | Two arms | Pelvis, spine, chest, head |

---

## 8. Still open

- **Filters:** the pipeline is ready, but the moving-average and threshold filters aren't implemented yet.
- **Left/right, the unit (785) and the starting pose (arms down)** are our best estimates. A recording of a known movement would confirm them.
- **Drift can only be fixed properly with accelerometer data**, which this export doesn't have.
- **4D** could be averaged with 3D to make the torso steadier.
