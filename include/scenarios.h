#ifndef SCENARIOS_H
#define SCENARIOS_H

#include "syscalls.h"

#define SCENARIO_COUNT 7
#define MAX_SCENARIO_STEPS 4

typedef struct {
    const char *narration;
    int pid;
    long long virtual_address;
    AccessType access_type;
} ScenarioStep;

typedef struct {
    const char *id;
    const char *title;
    const char *tag;
    const char *description;
    const char *concept;
    const char *explanation;
    void (*prepare)(SimSession *sess, ScenarioStep *steps, int *step_count);
} ScenarioDef;

const ScenarioDef *scenarios_all(int *out_count);
const ScenarioDef *scenario_find(const char *selector);

#endif /* SCENARIOS_H */
