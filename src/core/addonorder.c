#include "core/addonorder.h"
#include <stdlib.h>
#include <string.h>

static const char *ao_str(const cJSON *o, const char *k) {
  const cJSON *v = o ? cJSON_GetObjectItemCaseSensitive(o, k) : NULL;
  return cJSON_IsString(v) && v->valuestring ? v->valuestring : "";
}

static const char *ao_manifest_id(const cJSON *addon) {
  const cJSON *m = addon ? cJSON_GetObjectItemCaseSensitive(addon, "manifest") : NULL;
  return cJSON_IsObject(m) ? ao_str(m, "id") : "";
}

cJSON *addonorder_snapshot(const cJSON *addons) {
  if (!cJSON_IsArray(addons)) return NULL;
  cJSON *out = cJSON_CreateArray();
  if (!out) return NULL;
  const cJSON *a;
  cJSON_ArrayForEach(a, addons) {
    cJSON *e = cJSON_CreateObject();
    if (!e) { cJSON_Delete(out); return NULL; }
    cJSON_AddStringToObject(e, "id", ao_manifest_id(a));
    cJSON_AddStringToObject(e, "url", ao_str(a, "transportUrl"));
    cJSON_AddItemToArray(out, e);
  }
  return out;
}

cJSON *addonorder_apply(const cJSON *addons, const cJSON *order) {
  if (!cJSON_IsArray(addons)) return NULL;
  int n = cJSON_GetArraySize(addons);
  int m = cJSON_IsArray(order) ? cJSON_GetArraySize(order) : 0;
  if (n == 0 || m == 0) return cJSON_Duplicate(addons, 1);

  const cJSON **items = calloc((size_t)n, sizeof *items);
  unsigned char *used = calloc((size_t)n, sizeof *used);
  const cJSON **slots = calloc((size_t)m, sizeof *slots);
  int *pick = malloc((size_t)m * sizeof *pick);
  cJSON *out = cJSON_CreateArray();
  if (!items || !used || !slots || !pick || !out) {
    free(items); free(used); free(slots); free(pick); cJSON_Delete(out);
    return NULL;
  }

  int i = 0;
  const cJSON *a;
  cJSON_ArrayForEach(a, addons) items[i++] = a;

  int j = 0;
  const cJSON *s;
  cJSON_ArrayForEach(s, order) { slots[j] = s; pick[j] = -1; j++; }

  /* Pass 1: match exact transportUrl so duplicate manifest IDs preserve distinct positions */
  for (j = 0; j < m; j++) {
    const char *url = ao_str(slots[j], "url");
    if (!url[0]) continue;
    for (i = 0; i < n; i++) {
      if (used[i]) continue;
      if (!strcmp(ao_str(items[i], "transportUrl"), url)) {
        used[i] = 1;
        pick[j] = i;
        break;
      }
    }
  }

  /* Pass 2: fall back to manifest.id when an addon was reconfigured and its transportUrl changed */
  for (j = 0; j < m; j++) {
    if (pick[j] >= 0) continue;
    const char *id = ao_str(slots[j], "id");
    if (!id[0]) continue;
    for (i = 0; i < n; i++) {
      if (used[i]) continue;
      if (!strcmp(ao_manifest_id(items[i]), id)) {
        used[i] = 1;
        pick[j] = i;
        break;
      }
    }
  }

  /* Pass 3: emit matched addons in custom order, then any remaining/new addons in original order */
  for (j = 0; j < m; j++) {
    if (pick[j] >= 0) {
      cJSON *dup = cJSON_Duplicate(items[pick[j]], 1);
      if (dup) cJSON_AddItemToArray(out, dup);
    }
  }
  for (i = 0; i < n; i++) {
    if (!used[i]) {
      cJSON *dup = cJSON_Duplicate(items[i], 1);
      if (dup) cJSON_AddItemToArray(out, dup);
    }
  }

  free(items);
  free(used);
  free(slots);
  free(pick);
  return out;
}

int addonorder_move(cJSON *addons, int from, int to) {
  if (!cJSON_IsArray(addons)) return 0;
  int n = cJSON_GetArraySize(addons);
  if (from < 0 || from >= n || to < 0 || to >= n || from == to) return 0;
  cJSON *it = cJSON_DetachItemFromArray(addons, from);
  if (!it) return 0;
  if (!cJSON_InsertItemInArray(addons, to, it)) {
    cJSON_InsertItemInArray(addons, from, it);
    return 0;
  }
  return 1;
}
