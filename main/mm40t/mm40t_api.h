#pragma once
#include "cJSON.h"
typedef struct GlobalState GlobalState;
/* GET /api/costean/mm40t */
cJSON *mm40t_status_json(GlobalState *gs);
/* PATCH /api/costean {"mm40t": {...}}: NULL on success, else a user-readable reason (nothing is changed). */
const char *mm40t_patch(GlobalState *gs, const cJSON *obj);
/* PATCH /api/system guard: refuses frequency/coreVoltage/temptarget/manualFanSpeed/minFanSpeed/hostname outside the 40T limits. */
const char *mm40t_check_system_patch(const cJSON *root);
