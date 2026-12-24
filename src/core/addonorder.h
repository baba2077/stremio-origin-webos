/* Pure cJSON helpers for custom addon ordering, snapshot creation, and sync-safe reapplication. */
#ifndef SB_ADDONORDER_H
#define SB_ADDONORDER_H
#include "cJSON.h"

cJSON *addonorder_snapshot(const cJSON *addons);
cJSON *addonorder_apply(const cJSON *addons, const cJSON *order);
int    addonorder_move(cJSON *addons, int from, int to);
#endif
