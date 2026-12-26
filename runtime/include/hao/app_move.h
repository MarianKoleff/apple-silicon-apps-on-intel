#ifndef HAO_APP_MOVE_H
#define HAO_APP_MOVE_H
#include <stdbool.h>
#include <stddef.h>
/* LOCAL ADDITION. Linked identity shim (app_move.c) to runtime (app_update.c): true when the runtime has answered, with the result and errno set. */
typedef bool (*hao_app_move_fn)(int from_folder, const char *from, int to_folder, const char *to, unsigned flags, int *answer);
void hao_identity_set_app_move(hao_app_move_fn);
void hao_app_update_init(void);
#endif
