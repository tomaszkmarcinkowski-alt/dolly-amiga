#ifndef DOLLY_AMIGA_REQUESTER_H
#define DOLLY_AMIGA_REQUESTER_H

struct Window;

/* Positive 1-based choice, or zero for cancellation or the last of multiple buttons. */
int dolly_amiga_easy_request(struct Window *parent,const char *title,const char *body,
                            const char *first,const char *second,const char *third);
/* Unformat preflight refused before any sector writes. */
extern const char dolly_amiga_unformat_write_unavailable[];
void dolly_amiga_unformat_refusal_request(struct Window *,const char *reason);

#ifdef DOLLY_QA_SHAPESHIFTER_RESIZE
int dolly_amiga_number_request(struct Window *,const char *,const char *,unsigned long *);
#endif

/* Plain, fitted Dolly message when the system requester is unsuitable. */
int dolly_amiga_message_request(struct Window *parent,const char *title,const char *body,
                               const char *first,const char *second,const char *third);
/* Read-only scrollable evidence with a fixed question and safety note. */
int dolly_amiga_evidence_request(struct Window *parent,const char *title,const char *body,
                                const char *question,const char *note,
                                const char *accept,const char *cancel);
int dolly_amiga_warning_request(struct Window *parent,const char *title,const char *body,
                               const char *const *buttons,unsigned count,int timed,int destructive);
#endif
