#include "core/addonorder.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static cJSON *mk_addon(const char *id, const char *url, const char *name) {
  cJSON *a = cJSON_CreateObject();
  cJSON *m = cJSON_CreateObject();
  cJSON_AddStringToObject(m, "id", id);
  cJSON_AddStringToObject(m, "name", name);
  cJSON_AddItemToObject(a, "manifest", m);
  cJSON_AddStringToObject(a, "transportUrl", url);
  return a;
}

static const char *url_at(const cJSON *arr, int i) {
  const cJSON *a = cJSON_GetArrayItem(arr, i);
  const cJSON *u = a ? cJSON_GetObjectItemCaseSensitive(a, "transportUrl") : NULL;
  return cJSON_IsString(u) ? u->valuestring : "";
}

static const char *id_at(const cJSON *arr, int i) {
  const cJSON *a = cJSON_GetArrayItem(arr, i);
  const cJSON *m = a ? cJSON_GetObjectItemCaseSensitive(a, "manifest") : NULL;
  const cJSON *id = m ? cJSON_GetObjectItemCaseSensitive(m, "id") : NULL;
  return cJSON_IsString(id) ? id->valuestring : "";
}

static void assert_urls(const cJSON *arr, const char *const *want, int n) {
  assert(cJSON_IsArray(arr));
  assert(cJSON_GetArraySize(arr) == n);
  for (int i = 0; i < n; i++) {
    if (strcmp(url_at(arr, i), want[i]) != 0) {
      fprintf(stderr, "mismatch at %d: got '%s', want '%s'\n", i, url_at(arr, i), want[i]);
      exit(1);
    }
  }
}

int main(void) {
  /* 1. Move up, down, to top, to bottom, and invalid bounds */
  cJSON *list = cJSON_CreateArray();
  cJSON_AddItemToArray(list, mk_addon("cinemeta", "https://c/m.json", "Cinemeta"));
  cJSON_AddItemToArray(list, mk_addon("mediafusion", "https://mf/m.json", "MediaFusion"));
  cJSON_AddItemToArray(list, mk_addon("comet", "https://comet/m.json", "Comet"));
  cJSON_AddItemToArray(list, mk_addon("streamtotorr", "https://stt/m.json", "StreamToTorr"));

  assert(addonorder_move(NULL, 0, 1) == 0);
  assert(addonorder_move(list, 1, 1) == 0);
  assert(addonorder_move(list, -1, 0) == 0);
  assert(addonorder_move(list, 0, 4) == 0);
  assert(addonorder_move(list, 4, 0) == 0);

  /* Move Comet (2) up to 0 */
  assert(addonorder_move(list, 2, 0) == 1);
  const char *w1[] = { "https://comet/m.json", "https://c/m.json", "https://mf/m.json", "https://stt/m.json" };
  assert_urls(list, w1, 4);

  /* Move StreamToTorr (3) up to 1 */
  assert(addonorder_move(list, 3, 1) == 1);
  const char *w2[] = { "https://comet/m.json", "https://stt/m.json", "https://c/m.json", "https://mf/m.json" };
  assert_urls(list, w2, 4);

  /* Move Comet (0) down to 2 */
  assert(addonorder_move(list, 0, 2) == 1);
  const char *w3[] = { "https://stt/m.json", "https://c/m.json", "https://comet/m.json", "https://mf/m.json" };
  assert_urls(list, w3, 4);

  /* Move StreamToTorr (0) to bottom (3), then back to 1, Comet to 0, StreamToTorr to 1 */
  assert(addonorder_move(list, 0, 3) == 1);
  assert(addonorder_move(list, 3, 1) == 1);
  assert(addonorder_move(list, 2, 0) == 1);
  assert(addonorder_move(list, 2, 1) == 1);
  assert_urls(list, w2, 4);

  /* 2. Snapshot + apply preserves custom order */
  cJSON *ord = addonorder_snapshot(list);
  assert(cJSON_IsArray(ord) && cJSON_GetArraySize(ord) == 4);

  cJSON *synced = cJSON_CreateArray();
  cJSON_AddItemToArray(synced, mk_addon("cinemeta", "https://c/m.json", "Cinemeta"));
  cJSON_AddItemToArray(synced, mk_addon("mediafusion", "https://mf/m.json", "MediaFusion"));
  cJSON_AddItemToArray(synced, mk_addon("comet", "https://comet/m.json", "Comet"));
  cJSON_AddItemToArray(synced, mk_addon("streamtotorr", "https://stt/m.json", "StreamToTorr"));
  cJSON *re = addonorder_apply(synced, ord);
  assert_urls(re, w2, 4);
  cJSON_Delete(re);

  /* 3. Sync with newly added addon appends it at end */
  cJSON_AddItemToArray(synced, mk_addon("pangoplay", "https://pp/m.json", "PangoPlay"));
  re = addonorder_apply(synced, ord);
  const char *w4[] = { "https://comet/m.json", "https://stt/m.json", "https://c/m.json", "https://mf/m.json", "https://pp/m.json" };
  assert_urls(re, w4, 5);
  cJSON_Delete(re);

  /* 4. Sync with removed addon drops it cleanly without shifting custom order */
  cJSON_DeleteItemFromArray(synced, 1); /* remove MediaFusion */
  re = addonorder_apply(synced, ord);
  const char *w5[] = { "https://comet/m.json", "https://stt/m.json", "https://c/m.json", "https://pp/m.json" };
  assert_urls(re, w5, 4);
  cJSON_Delete(re);

  /* 5. Duplicate manifest.id with distinct transportUrl keeps exact positions via Pass 1 */
  cJSON *dupList = cJSON_CreateArray();
  cJSON_AddItemToArray(dupList, mk_addon("comet", "https://comet/cfg1/m.json", "Comet 4K"));
  cJSON_AddItemToArray(dupList, mk_addon("cinemeta", "https://c/m.json", "Cinemeta"));
  cJSON_AddItemToArray(dupList, mk_addon("comet", "https://comet/cfg2/m.json", "Comet 1080p"));
  /* Desired order: Comet 1080p, Cinemeta, Comet 4K */
  assert(addonorder_move(dupList, 2, 0) == 1);
  assert(addonorder_move(dupList, 2, 1) == 1);
  cJSON *dupOrd = addonorder_snapshot(dupList);

  cJSON *dupSync = cJSON_CreateArray();
  cJSON_AddItemToArray(dupSync, mk_addon("comet", "https://comet/cfg1/m.json", "Comet 4K"));
  cJSON_AddItemToArray(dupSync, mk_addon("cinemeta", "https://c/m.json", "Cinemeta"));
  cJSON_AddItemToArray(dupSync, mk_addon("comet", "https://comet/cfg2/m.json", "Comet 1080p"));
  re = addonorder_apply(dupSync, dupOrd);
  const char *wdup[] = { "https://comet/cfg2/m.json", "https://c/m.json", "https://comet/cfg1/m.json" };
  assert_urls(re, wdup, 3);
  cJSON_Delete(re);

  /* 6. Reconfigured addon (URL changed, manifest.id same) keeps saved slot via Pass 2 */
  cJSON *reconf = cJSON_CreateArray();
  cJSON_AddItemToArray(reconf, mk_addon("cinemeta", "https://c/m.json", "Cinemeta"));
  cJSON_AddItemToArray(reconf, mk_addon("mediafusion", "https://mf/m.json", "MediaFusion"));
  cJSON_AddItemToArray(reconf, mk_addon("comet", "https://comet/new-token/m.json", "Comet"));
  cJSON_AddItemToArray(reconf, mk_addon("streamtotorr", "https://stt/m.json", "StreamToTorr"));
  re = addonorder_apply(reconf, ord);
  const char *wreconf[] = { "https://comet/new-token/m.json", "https://stt/m.json", "https://c/m.json", "https://mf/m.json" };
  assert_urls(re, wreconf, 4);
  assert(strcmp(id_at(re, 0), "comet") == 0);
  cJSON_Delete(re);

  /* 7. Null / empty order leaves original order untouched */
  re = addonorder_apply(synced, NULL);
  const char *worig[] = { "https://c/m.json", "https://comet/m.json", "https://stt/m.json", "https://pp/m.json" };
  assert_urls(re, worig, 4);
  cJSON_Delete(re);

  cJSON *empty = cJSON_CreateArray();
  re = addonorder_apply(synced, empty);
  assert_urls(re, worig, 4);
  cJSON_Delete(re);
  cJSON_Delete(empty);

  assert(addonorder_snapshot(NULL) == NULL);
  assert(addonorder_apply(NULL, ord) == NULL);

  cJSON_Delete(dupSync);
  cJSON_Delete(dupOrd);
  cJSON_Delete(dupList);
  cJSON_Delete(reconf);
  cJSON_Delete(synced);
  cJSON_Delete(ord);
  cJSON_Delete(list);
  printf("addonorder: all tests passed\n");
  return 0;
}
