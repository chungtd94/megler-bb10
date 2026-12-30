#pragma once
typedef struct navigator_invoke_invocation_t navigator_invoke_invocation_t;
int navigator_invoke_invocation_create(navigator_invoke_invocation_t **inv);
int navigator_invoke_invocation_set_id(navigator_invoke_invocation_t *inv, const char *id);
int navigator_invoke_invocation_set_target(navigator_invoke_invocation_t *inv, const char *target);
int navigator_invoke_invocation_set_action(navigator_invoke_invocation_t *inv, const char *action);
int navigator_invoke_invocation_set_type(navigator_invoke_invocation_t *inv, const char *type);
int navigator_invoke_invocation_set_uri(navigator_invoke_invocation_t *inv, const char *uri);
int navigator_invoke_invocation_send(navigator_invoke_invocation_t *inv);
void navigator_invoke_invocation_destroy(navigator_invoke_invocation_t *inv);
