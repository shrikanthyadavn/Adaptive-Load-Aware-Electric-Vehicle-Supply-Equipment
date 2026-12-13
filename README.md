# Adaptive Load-Aware Decentralized Electric Vehicle Supply Equipment (EVSE)

## Overview

Adaptive Load-Aware Decentralized Electric Vehicle Supply Equipment (EVSE) is a decentralized smart charging system designed for residential apartment buildings. The system dynamically regulates EV charging power based on real-time building load information to prevent overloading of the electrical infrastructure.

Unlike conventional load management solutions, the proposed system does not require a central controller, cloud connectivity, or communication between chargers. Each charger independently determines its charging power using building load data received through an RS485 communication network.

---

## Problem Statement

The increasing adoption of electric vehicles is creating additional demand on residential electrical systems. In apartment buildings, multiple EVs charging simultaneously can cause the total power demand to exceed the building's sanctioned load limit.

Traditional solutions use centralized energy management systems that increase cost, complexity, wiring requirements, and introduce a single point of failure.

This project proposes a decentralized architecture in which every charger independently reacts to the building load without requiring coordination from a central controller.

---

## Objectives

- Prevent building overload during EV charging.
- Eliminate the need for a centralized controller.
- Enable independent charger operation.
- Improve scalability for multi-charger installations.
- Reduce cost and system complexity.
- Maintain stable charging operation under varying load conditions.

---

## System Description

The system consists of one Main Node and two Charger Nodes.

### Main Node

The Main Node is built using an ESP32 and an INA219 current sensor. It continuously measures the building load and broadcasts the load information to all charger nodes through an RS485 communication bus.

### Charger Nodes

Each Charger Node consists of an ESP32, INA219 sensor, LM2596 buck converter, and battery load. The charger receives building load information from the Main Node and independently determines its charging power.

No communication occurs between chargers.

---

## Operating Principle

1. The Main Node measures the building load current.
2. The measured load value is transmitted over RS485.
3. Charger Nodes receive the load information.
4. Each charger compares the received load value with its local threshold.
5. When the load approaches the threshold, charging power is reduced immediately.
6. When the load returns to a safe range, charging power is gradually restored.
7. A random recovery delay prevents multiple chargers from increasing power simultaneously.

---

## Adaptive Control Strategy

### Fast Ramp-Down

When the measured building load exceeds the threshold:

- Charging power is reduced immediately.
- Overload conditions are prevented.
- Electrical infrastructure is protected.

### Slow Ramp-Up

When the building load returns below the threshold:

- Charging power is restored gradually.
- System stability is improved.
- Oscillations are minimized.

### Randomized Recovery

Each charger applies a different random delay before increasing charging power. This prevents synchronized charging surges when multiple chargers attempt to recover simultaneously.

---

## Hardware Components

### ESP32 Development Board (3 Units)

- One Main Node
- Two Charger Nodes

### INA219 Current Sensor (3 Units)

- Building load monitoring
- Charger current monitoring

### MAX485 RS485 Module (3 Units)

- Communication between nodes

### LM2596 Buck Converter (2 Units)

- PWM-controlled charging power regulation

### Isolation Transformer

- AC voltage step-down and isolation

### Bridge Rectifier

- AC to DC conversion

### 2S Li-ion Battery Pack (2 Units)

- Charging load

### Resistive Load

- Building load emulation

### ACS712 and ZMPT101B Sensors

- Reference sensors for future AC-side implementation

---

## Prototype Implementation

The developed prototype consists of:

- Three ESP32 microcontrollers
- Three INA219 current sensors
- Three MAX485 communication modules
- Two LM2596 buck converters
- Two 2S Li-ion battery packs
- RS485 communication network
- Building load emulation circuit

The prototype validates decentralized load management and adaptive charging control under varying load conditions.

---

## Results

The developed system successfully demonstrates:

- Real-time building load monitoring
- Reliable RS485 communication
- Independent charger operation
- Fast overload response
- Stable power recovery
- Prevention of simultaneous charging surges

The decentralized architecture provides a low-cost and scalable solution for residential EV charging applications.

---

## Conclusion

A decentralized load-aware EV charging system was successfully designed and implemented using ESP32 microcontrollers and RS485 communication. The system continuously monitors the building load and enables each charger to independently regulate its charging power without requiring a central controller or direct communication between chargers.

The proposed approach improves scalability, reduces system complexity, and provides a practical solution for apartment-based EV charging infrastructure.

---

## Future Scope

- AC-side power monitoring
- Integration with commercial EV chargers
- Dynamic threshold allocation
- Priority-based charging
- IoT-based remote monitoring
- Mobile application integration
- Large-scale multi-charger deployment

---


## Project Team

**Department of Electrical and Electronics Engineering**  
New Horizon College of Engineering, Bengaluru

| Name | USN |
|---|---|
| N S Soujanya | 1NH23EE060 |
| N Shrikanth | 1NH23EE061 |
| Nisarga V S | 1NH23EE064 |
| Shashank A | 1NH23EE094 |

### Project Guide

**Kavitha CH
