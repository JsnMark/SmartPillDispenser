#include <Arduino.h>
#include <AccelStepper.h>
#include "config.h"
#include "dispenser.h"

static AccelStepper stepper(AccelStepper::FULL4WIRE, IN1_PIN,IN3_PIN,IN2_PIN,IN4_PIN);
static bool stepperMoving = false;

void initStepper(){
    stepper.setMaxSpeed(500);
    stepper.setAcceleration(200);
    // The motor has no position sensor, so whatever angle the wheel is at on power-up is taken as 0 degrees.
    // Line the wheel up with its home position by hand before turning the board on.
    stepper.setCurrentPosition(0);
    stepper.disableOutputs(); // coils off until we need to move
    Serial.println("Stepper: current position set as 0 degrees");
}

void startDispense(){
    Serial.println("Object detected, rotating 90 degrees clockwise");
    stepper.enableOutputs();
    stepper.move(STEPPER_CW_DIR * DISPENSE_STEPS); // relative to current position
    stepperMoving = true;
}

void handleStepperMotor(){
    if(!stepperMoving) return;
    stepper.run();
    if(stepper.distanceToGo() == 0){
        stepperMoving = false;
        stepper.disableOutputs(); // stop powering the coils so the motor/driver don't heat up
        // keep the position within one revolution so it reads as an angle and never grows without bound
        // (setCurrentPosition is only safe here because the motor has stopped)
        stepper.setCurrentPosition(((stepper.currentPosition() % STEPS_PER_REV) + STEPS_PER_REV) % STEPS_PER_REV);
        Serial.printf("Rotation done, now at %.1f degrees\n", positionDegrees());
    }
}

bool isDispensing(){
    return stepperMoving;
}

float positionDegrees(){
    // steps are counted in the motor's own direction. flip so clockwise always counts up
    long steps = STEPPER_CW_DIR * stepper.currentPosition();
    steps = ((steps % STEPS_PER_REV) + STEPS_PER_REV) % STEPS_PER_REV;
    return steps * 360.0f / STEPS_PER_REV;
}
