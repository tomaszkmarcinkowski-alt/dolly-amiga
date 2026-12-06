#ifndef DOLLY_AMIGA_REQUESTER_H
#define DOLLY_AMIGA_REQUESTER_H

struct Window;

/* Positive 1-based choice, or zero for cancellation or the last of multiple buttons. */
int dolly_amiga_easy_request(struct Window *parent,const char *title,const char *body,
                            const char *first,const char *second,const char *third);
/* Plain, fitted Dolly message when the system requester is unsuitable. */
int dolly_amiga_message_request(struct Window *parent,const char *title,const char *body,
                               const char *first,const char *second,const char *third);
int dolly_amiga_role_request(struct Window *parent,const char *title,const char *body,
                            const char *first,const char *second,const char *third);
int dolly_amiga_warning_request(struct Window *parent,const char *title,const char *body,
                               const char *const *buttons,unsigned count,int timed,int destructive);
#endif
