# PowerPlay T20 Cricket League Scheduling

## Team Details
**Team Name:** FC_Barcelona  
**Member:** Archit Ram  

## Overview
This repository contains the source code for our highly optimized C++ scheduling engine. The algorithm utilizes $O(1)$ Recursive Backtracking to generate 100% mathematically valid baseline schedules (satisfying all hard constraints H1-H6) and employs a 10-Sweep Multi-Start Simulated Annealing algorithm (exploring 10+ million configurations) to maximize the objective function $\mathcal{J}$.

## Compilation Instructions
The solver is written in C++17 and relies on the open-source `nlohmann/json.hpp` library for input parsing. To compile the engine, run the following command in your terminal:

```bash
g++ -std=c++17 -O3 -o solver solver.cpp
```

## Run Instructions
The executable accepts the evaluation dataset directory as a command-line argument and dynamically parses all parameters. It will automatically export the optimized `schedule.json` into the provided directory. 

To run the solver:
```bash
./solver <instance_directory>
```
*Example:* `./solver inst_1`

## AI Usage Declaration
In compliance with hackathon rules, I would like to declare that I utilized Gemini and Antigravity as pair-programming assistants to help ideate and structure the C++ optimization logic.
