#ifndef DISPENSER_H
#define DISPENSER_H

void initStepper();

// Starts a non-blocking 90 degree clockwise rotation.
void startDispense();

// Call every loop iteration; takes at most one step per call.
void handleStepperMotor();

bool isDispensing();

// Angle relative to where the wheel was at power-up, 0 to <360, clockwise positive.
float positionDegrees();

#endif // DISPENSER_H
