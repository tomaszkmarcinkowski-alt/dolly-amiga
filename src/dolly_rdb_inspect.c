#include "dolly_dos_args.h"
/* Host-only read-only RDB inspector. */
#include "dolly_rdb.h"
#include "dolly_rdb_survey.h"
#include "dolly_rdb_history.h"
#include "dolly_rdb_audit.h"
#include "dolly_capacity_audit.h"
#include "dolly_maxtransfer.h"
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <errno.h>
#include <stdint.h>
#include <signal.h>
#include <string.h>
#include <sys/stat.h>
static int parse_u64(const char *s,uint64_t *v){
 char *end;unsigned long long n;
 if(!s||!*s||*s=='-')return 0;
 errno=0;n=strtoull(s,&end,0);
 if(errno||*end!='\0')return 0;
 *v=(uint64_t)n;return 1;
}
static volatile sig_atomic_t stopped;
static void stop_survey(int signo){(void)signo;stopped=1;}
static int survey_poll(void *context,uint64_t scanned){
 (void)context;(void)scanned;return !stopped;
}
typedef struct ShortlistEntry {
 uint64_t start_lba;
 uint32_t min_blocks,max_blocks,part_blocks;
} ShortlistEntry;
typedef struct PlanEntry {
 uint64_t start_lba;
 uint32_t dos_type;
 DollyRdbPartEvidence part;
} PlanEntry;
typedef struct SurveyOutput {
 ShortlistEntry list[DOLLY_RDB_SURVEY_MAX_CANDIDATES];
 PlanEntry plan[DOLLY_RDB_SURVEY_MAX_CANDIDATES];
 unsigned count, plan_count;
} SurveyOutput;
static void show_candidate(void *context,const DollyRdbCandidate *c){
 SurveyOutput *out=context;
 printf("Candidate: start LBA=%" PRIu64 " byte=%" PRIu64 " DOS/%u root=%" PRIu32
        " bitmap_pages=%" PRIu32 " volume=\"%s\"\n",
        c->start_lba,c->start_lba*512u,(unsigned)(c->dos_type&0xffu),
        c->root_block,c->bitmap_pages,c->volume);
 printf("  Bitmap-compatible length: %" PRIu32 "..%" PRIu32
        " sectors (not an exact partition end)\n",c->min_blocks,c->max_blocks);
 printf("  Sector range: %" PRIu64 "..%" PRIu64 " (last sector could be %" PRIu64 ")\n",
        c->start_lba,c->start_lba+c->min_blocks-1u,c->start_lba+c->max_blocks-1u);
 if(c->midpoint_min)
  printf("  Length if root is central: %" PRIu32 "..%" PRIu32 " sectors (hint only)\n",
         c->midpoint_min,c->midpoint_max);
 else puts("  No compatible midpoint length.");
 switch(c->relation){
 case DOLLY_CANDIDATE_NO_EARLIER_OVERLAP:
  puts("  No earlier supported candidate overlaps this start.");break;
 case DOLLY_CANDIDATE_CONTAINED:
  printf("  Fully contained by candidate at LBA %" PRIu64 "; exclude from recovery plan.\n",c->enclosing_lba);break;
 case DOLLY_CANDIDATE_START_INSIDE:
  printf("  Start inside candidate at LBA %" PRIu64 ", end uncertain; review, do not auto-select.\n",c->enclosing_lba);break;
 case DOLLY_CANDIDATE_POSSIBLE_OVERLAP:
  printf("  Possible overlap with candidate at LBA %" PRIu64 "; review, do not auto-select.\n",c->enclosing_lba);break;
 default:puts("  Relationships not assessed; requires a complete whole-image survey.");break;
 }
 if(c->later_conflict)
  puts("  An unresolved overlap with a later start also blocks the shortlist.");
 const DollyRdbPartEvidence e=c->part;
 if(e.status==DOLLY_PART_CORROBORATES){
  printf("  Surviving PART at LBA %" PRIu32 " corroborates %" PRIu32 "..%" PRIu32
         " cylinders, %" PRIu32 " heads x %" PRIu32 " blocks/track, device \"%s\".\n",
         e.descriptor_lba,e.low_cylinder,e.high_cylinder,e.heads,e.blocks_per_track,e.device);
  printf("  PART extent: LBA %" PRIu64 "..%" PRIu64 " (%" PRIu32 " sectors; evidence, not proof).\n",
         c->start_lba,c->start_lba+e.blocks-1u,e.blocks);
  if(e.settings_conflict)
   printf("  PART settings conflict: LBA %" PRIu32 " and LBA %" PRIu32
          "; geometry agrees, settings not selected.\n",e.descriptor_lba,e.conflicting_settings_lba);

 }else if(e.status==DOLLY_PART_CONFLICT)
  printf("  Conflicting PART evidence at LBA %" PRIu32 "; exclude from recovery shortlist.\n",e.descriptor_lba);

 if(dolly_rdb_candidate_shortlisted(c) && out->count<DOLLY_RDB_SURVEY_MAX_CANDIDATES)
  out->list[out->count++]=(ShortlistEntry){c->start_lba,c->min_blocks,c->max_blocks,
      e.status==DOLLY_PART_CORROBORATES?e.blocks:0};
 if(dolly_rdb_candidate_plan_member(c) && out->plan_count<DOLLY_RDB_SURVEY_MAX_CANDIDATES)
  out->plan[out->plan_count++]=(PlanEntry){c->start_lba,c->dos_type,e};
}

static void show_part_settings(const DollyRdbPartSettings *s){
 const DollyMaxTransferClass advisory=dolly_maxtransfer_classify(s->max_transfer,1);
 printf("    Preserved PART values: Bootable=%s, Automount=%s, BootPri=%" PRId32
        ", Flags=0x%08" PRIX32 ", HostID=%" PRIu32 ", DevFlags=0x%08" PRIX32 ".\n",
        (s->part_flags&1u)?"yes":"no",(s->part_flags&2u)?"no":"yes",
        s->boot_priority,s->part_flags,s->host_id,s->device_flags);
 printf("    MaxTransfer=0x%08" PRIX32 " [%s], Mask=0x%08" PRIX32
        ", Buffers=%" PRIu32 ", BufMemType=0x%08" PRIX32 ", Interleave=%" PRIu32 ".\n",
        s->max_transfer,dolly_maxtransfer_class_name(advisory),s->mask,
        s->buffers,s->buffer_memory,s->interleave);
 fputs("    BootBlocks=",stdout);
 if(s->env_last>=19u)printf("%" PRIu32,s->boot_blocks);else fputs("not recorded",stdout);
 fputs(", Baud=",stdout);
 if(s->env_last>=17u)printf("%" PRIu32,s->baud);else fputs("not recorded",stdout);
 fputs(", Control=",stdout);
 if(s->env_last>=18u)printf("0x%08" PRIX32,s->control);else fputs("not recorded",stdout);
 printf(" (DosEnvec last index=%" PRIu32 ").\n",s->env_last);
 if(s->env_last>19u)puts("    Additional checksummed DosEnvec fields are not interpreted.");
 if(s->part_flags&~UINT32_C(3))puts("    Additional PART flag bits are not interpreted.");
}

static int show_plan(const DollyRdbSurveyPlan *p,const SurveyOutput *out){
 puts("Reconstruction plan (read-only; no RDB is written):");
 if(p->flags || !out->plan_count || out->plan_count!=p->exact_entries){
  puts("  BLOCKED. No partition rows proposed.");
  if(p->flags&DOLLY_RDB_PLAN_INCOMPLETE)
   puts("  Requires a complete whole-image survey.");
  if(p->flags&DOLLY_RDB_PLAN_NO_PARTITIONS)
   puts("  No non-nested candidate with corroborating PART evidence.");
  if(p->flags&DOLLY_RDB_PLAN_UNSUPPORTED_EXTENT)
   printf("  Non-nested or contradictory candidates without a safe exact extent: %u.\n",p->undecided);
  if(p->flags&DOLLY_RDB_PLAN_GEOMETRY_CONFLICT)
   puts("  PART geometry disagrees or does not tile the image with whole cylinders.");
  if(p->flags&DOLLY_RDB_PLAN_EXTENT_OVERLAP)
   puts("  Exact PART extents overlap.");
  if(p->flags&DOLLY_RDB_PLAN_UNMATCHED_PART)
   printf("  Surviving PART descriptors without a supported filesystem match: %u.\n",p->unmatched_parts);
  if(p->flags&DOLLY_RDB_PLAN_UNUSABLE_PART)
   printf("  Checksummed PART descriptors with unsupported geometry or invalid extents: %u.\n",
          p->unusable_parts);
  if(p->flags&DOLLY_RDB_PLAN_SETTINGS_CONFLICT)
   printf("  Conflicting PART settings need review for %u partition(s).\n",p->settings_conflicts);

  return 6;
 }
 puts("  For human review only. Unsupported or destroyed volumes may be absent.");
 printf("  Common PART geometry: %" PRIu32 " heads x %" PRIu32 " blocks/track;"
        " image implies %" PRIu32 " cylinders at 512 bytes/sector.\n",
        p->heads,p->blocks_per_track,p->image_cylinders);
 for(unsigned i=0;i<out->plan_count;++i){
  const PlanEntry *e=&out->plan[i];
  const DollyRdbPartEvidence b=e->part;
  printf("  Partition %u: LBA %" PRIu64 "..%" PRIu64 " (%" PRIu32 " sectors), DOS/%u"
         ", cylinders %" PRIu32 "..%" PRIu32 ", PART at LBA %" PRIu32 ", device \"%s\".\n",
         i+1u,e->start_lba,e->start_lba+b.blocks-1u,b.blocks,(unsigned)(e->dos_type&0xffu),
         b.low_cylinder,b.high_cylinder,b.descriptor_lba,b.device[0]?b.device:"unknown");
  show_part_settings(&b.settings);
 }
 const DollyRdbPlacement *m=&p->placement;
 printf("  Placement review: %u blank of %u prefix sectors; requires %u (RDSK + new PARTs).\n",
        m->blank_sectors,m->prefix_sectors,m->required);
 if(m->flags){
  puts("  Placement BLOCKED. No metadata sectors proposed.");
  if(m->flags&DOLLY_RDB_PLACE_EXISTING_RDSK)
   puts("  An existing RDSK signature must be reconciled first.");
  if(m->flags&DOLLY_RDB_PLACE_FOREIGN_MAP)
   puts("  A possible MBR/GPT map must be reconciled first.");
  if(m->flags&DOLLY_RDB_PLACE_AUXILIARY)
   puts("  Existing FSHD/LSEG/BADB metadata needs separate review.");
  if(m->flags&DOLLY_RDB_PLACE_NO_HEADER)
   puts("  No blank RDSK slot within the first 16 sectors of the allowed prefix.");
  if(m->flags&DOLLY_RDB_PLACE_NO_ROOM)
   puts("  Not enough zero-filled sectors for a new independent chain.");
 }else{
  printf("  Proposed RDSK sector: LBA %u.\n",m->sector[0]);
  for(unsigned i=1;i<m->count;++i)
   printf("  Proposed new PART %u sector: LBA %u.\n",i,m->sector[i]);
  puts("  All nonzero sectors, including the surviving PARTs, are excluded.");
  puts("  Zero-filled slots are evidence, not proof; review on a disposable copy only.");
 }
 puts("  Recorded values are not a recommendation for the current controller.");
 puts("  Not established by this plan: filesystem driver records and device-wide RDB settings.");
 return m->flags?6:0;
}

static int is_regular_image(const char *path){
#ifdef _WIN32
 struct _stat64 st;
 return _stat64(path,&st)==0 && (st.st_mode&_S_IFMT)==_S_IFREG;
#else
 struct stat st;
 return stat(path,&st)==0 && S_ISREG(st.st_mode);
#endif
}
enum { MODE_SURVEY, MODE_PLAN, MODE_HISTORY, MODE_CHECK };

typedef struct HistoryOutput {
 DollyRdbBaseline baseline;
 const DollyRdb *map;
 unsigned current, unlisted, overlaps, unclassified, shared_start;
} HistoryOutput;

static void show_baseline(const DollyRdbBaseline *r,const DollyRdb *map){
 const char *classification="not verified";
 switch(r->status){
 case DOLLY_RDB_BASELINE_ABSENT:classification="not found";break;
 case DOLLY_RDB_BASELINE_CONSISTENT:classification="structurally consistent";break;
 case DOLLY_RDB_BASELINE_DAMAGED:classification="damaged or inconsistent";break;
 case DOLLY_RDB_BASELINE_AMBIGUOUS:classification="ambiguous (multiple possible headers)";break;
 default:break;
 }
 printf("Current RDB: %s.\n",classification);
 printf("Header evidence: valid=%u invalid checksum=%u unsupported sector size=%u.\n",
        r->valid_headers,r->bad_headers,r->unsupported_headers);
 if(r->status!=DOLLY_RDB_BASELINE_CONSISTENT) {
  printf("Parser status: %s.\n",dolly_rdb_status_name(r->parser_status));
  if(r->collision_flags)printf("RDB overlaps or invalid metadata locations: $%08" PRIX32 ".\n",r->collision_flags);
  if(r->capacity_flags)printf("RDB geometry/capacity observations: $%08" PRIX32 ".\n",r->capacity_flags);
  puts("No current map trusted for comparison.");
  return;
 }
 printf("Current reference: %u PART record(s). Not a check of file contents or original layout.\n",
        map->partition_count);
 if(r->ancillary_unverified)
  puts("Driver, bad-block or drive-init metadata is not qualified by this check.");
 if(r->capacity_flags&DOLLY_CAPACITY_GEOMETRY_SMALLER)
  puts("Image extends beyond the declared geometry; the tail is not certified free.");
 for(unsigned i=0;i<map->partition_count;++i) {
  const DollyPartition *p=&map->partitions[i];
  printf("  Current PART %u: LBA %" PRIu64 "..%" PRIu64 ", DosType $%08" PRIX32 ".\n",
         i+1u,p->start_bytes/512u,(p->start_bytes+p->length_bytes)/512u-1u,p->dos_type);
 }
}

static void show_history_candidate(void *context,const DollyRdbCandidate *c){
 HistoryOutput *view=context;
 const DollyRdbHistoryMatch m=dolly_rdb_history_match(&view->baseline,view->map,c);
 printf("Evidence at LBA %" PRIu64 ": DOS/%u, root LBA %" PRIu64
        ", last LBA %" PRIu64 "..%" PRIu64 ".\n",
        c->start_lba,(unsigned)(c->dos_type&0xffu),c->start_lba+c->root_block,
        c->start_lba+c->min_blocks-1u,c->start_lba+c->max_blocks-1u);
 switch(m.kind){
 case DOLLY_HISTORY_CURRENT_START:
  ++view->current;
  printf("  Matches current PART %u; excluded from historical candidates. Age not established.\n",m.current_index);
  break;
 case DOLLY_HISTORY_SHARED_START:
  ++view->shared_start;
  printf("  Shares start with current PART %u, but DosType or extent is not confirmed.\n",m.current_index);
  puts("  Unresolved generation; use Disk Vet on a copy. No overwritten files identified.");
  break;
 case DOLLY_HISTORY_UNLISTED:
 case DOLLY_HISTORY_UNLISTED_OVERLAP:
  ++view->unlisted;
  puts("  Not explained by the current map. Could be an older volume or an embedded image.");
  if(m.kind==DOLLY_HISTORY_UNLISTED_OVERLAP){
   ++view->overlaps;
   puts(m.certain_overlap?"  Candidate footprint intersects a current PART.":
                           "  Possible overlap with a current PART; historical end is not known.");
   puts("  Overwrite risk, not proof: use Disk Vet on a copy before recovery.");
  }
  if(c->relation==DOLLY_CANDIDATE_CONTAINED)
   printf("  Also contained by a candidate at LBA %" PRIu64
          "; do not infer whether nested or older from geometry alone.\n",c->enclosing_lba);
  break;
 default:
  ++view->unclassified;
  puts("  No trusted comparison (unverified current map or incomplete sweep).");
  break;
 }
}

static int survey_cli(int argc,char **argv,int mode){
 DollyBlockSource *source=NULL;
 uint64_t first=0,count=0;
 if(argc<3 || argc>5 || (mode!=MODE_SURVEY && argc!=3) || (argc>=4 && !parse_u64(argv[3],&first)) ||
    (argc>=5 && (!parse_u64(argv[4],&count) || !count))){
  fputs("Usage: dolly-rdb --survey IMAGE [FIRST_LBA [SECTOR_COUNT]]\n       dolly-rdb --plan IMAGE\n       dolly-rdb FROM IMAGE CHECK|HISTORY\n",stderr);
  return 20;
 }
 if(!is_regular_image(argv[2]) || dolly_block_open_file(argv[2],&source)!=DOLLY_BLOCK_OK){
  fprintf(stderr,"Cannot open a regular image file read-only: %s\n",argv[2]);return 20;
 }
 const uint64_t bytes=dolly_block_size(source),sectors=bytes/512u;
 if(first>=sectors || count>sectors-first){
  fputs("Survey range is outside the complete sectors of the image.\n",stderr);
  dolly_block_close(source);return 20;
 }
 if(!count)count=sectors-first;
 if(bytes%512u)fputs("Warning: the incomplete final sector is ignored.\n",stderr);
 DollyRdb *map=NULL;
 HistoryOutput history={0};
 if(mode==MODE_CHECK || mode==MODE_HISTORY){
  map=malloc(sizeof(*map));
  if(!map){dolly_block_close(source);return 20;}
  history.baseline=dolly_rdb_baseline(source,map);
  history.map=map;
  show_baseline(&history.baseline,map);
  if(mode==MODE_CHECK){
   free(map);dolly_block_close(source);
   if(history.baseline.status==DOLLY_RDB_BASELINE_CONSISTENT)return 0;
   if(history.baseline.status==DOLLY_RDB_BASELINE_ABSENT)return 5;
   return history.baseline.parser_status==DOLLY_RDB_READ_ERROR?10:6;
  }
  puts("History mode: keep current RDB unchanged and exclude only its matched candidates.");
  puts("Findings are forensic leads, not a reconstruction or a file recovery.");
 }
 puts("Dolly RDB Survey [read-only, experimental; no reconstruction is written]");
 printf("Searching %" PRIu64 " sectors from LBA %" PRIu64 ".\n",count,first);
 fflush(stdout);
 SurveyOutput out={0};
 const DollyRdbSurveyHooks hooks={mode==MODE_HISTORY?(void *)&history:(void *)&out,
     survey_poll,mode==MODE_HISTORY?show_history_candidate:show_candidate};
 if(signal(SIGINT,stop_survey)==SIG_ERR)
  fputs("Warning: could not install a graceful Ctrl-C handler.\n",stderr);
 const DollyRdbSurveyReport r=dolly_rdb_survey(source,first,count,&hooks);
 dolly_block_close(source);
 free(map);
 printf("Scanned=%" PRIu64 " DosType hits=%" PRIu64 " candidates=%" PRIu64
        " zero root pointers=%" PRIu64 "\n",r.sectors_scanned,r.signature_hits,
        r.candidates,r.zero_root_pointers);
 if(mode==MODE_HISTORY){
  printf("History: current=%u unlisted=%u possible overwrite=%u unclassified=%u shared start=%u.\n",
         history.current,history.unlisted,history.overlaps,history.unclassified,history.shared_start);
  puts("Old files were not checked or recovered. Save any recovered data to another volume.");
 }else if(r.relationships_checked){
  printf("Relationships: contained=%u starts_inside=%u possible_overlap=%u shortlist=%u\n",
         r.contained,r.starts_inside,r.possible_overlap,r.shortlist);
  printf("Surviving PART evidence: matches=%u conflicts=%u\n",r.part_matches,r.part_conflicts);
  puts("Recovery shortlist (for boundary review, not a rebuilt RDB):");
  for(unsigned i=0;i<out.count;++i){
   const ShortlistEntry e=out.list[i];
   printf("  Start LBA=%" PRIu64 ", length candidates %" PRIu32 "..%" PRIu32 " sectors",
          e.start_lba,e.min_blocks,e.max_blocks);
   if(e.part_blocks)printf("; surviving PART suggests %" PRIu32 " sectors",e.part_blocks);
   puts(".");
  }
  if(!out.count)puts("  None.");
 }else puts("Relationships not reconciled. No shortlist produced.");
 if(r.status==DOLLY_SURVEY_CANDIDATE_LIMIT){
  fputs("Survey incomplete: candidate limit reached; relationships are unknown.\n",stderr);return 10;
 }

 if(r.status==DOLLY_SURVEY_STOPPED){fputs("Survey stopped; results are partial.\n",stderr);return 10;}
 if(r.status==DOLLY_SURVEY_READ_FAILED){
  fprintf(stderr,"Survey incomplete: read failure at/near LBA %" PRIu64 ": %s.\n",
          r.failed_lba,dolly_block_status_name(r.source_status));return 10;
 }
 if(r.status!=DOLLY_SURVEY_COMPLETE){
  fputs("Survey incomplete: insufficient memory or invalid range.\n",stderr);return 20;
 }
 if(mode==MODE_PLAN)return show_plan(&r.plan,&out);
 return r.candidates?0:5;
}
static int rdb_inspect(int argc,char **argv){
 DollyBlockSource *source=NULL;DollyRdb r;DollyRdbStatus s;
 uint64_t base=0,bs=512;unsigned i;
 if(argc<2||argc>4|| (argc>=3&&!parse_u64(argv[2],&base)) ||
    (argc>=4&&!parse_u64(argv[3],&bs)) || bs>UINT32_MAX){
  fprintf(stderr,"Usage: dolly-rdb IMAGE [BASE_OFFSET_BYTES] [DEVICE_BLOCK_BYTES]\n       dolly-rdb --survey IMAGE [FIRST_LBA [SECTOR_COUNT]]\n       dolly-rdb --plan IMAGE\n");return 20;
 }
 if(dolly_block_open_file(argv[1],&source)!=DOLLY_BLOCK_OK){
  fprintf(stderr,"Cannot open image read-only: %s\n",argv[1]);return 20;
 }
 s=dolly_rdb_scan(source,base,(uint32_t)bs,16,&r);
 if(s!=DOLLY_RDB_OK){fprintf(stderr,"RDB: %s\n",dolly_rdb_status_name(s));dolly_block_close(source);return 10;}
 printf("Dolly RDB Inspector [read-only, experimental]\n");
 printf("RDSK base offset: %" PRIu64 " bytes; block: %u bytes; RDSK at block %u\n",
        base,r.block_bytes,r.header_block);
 printf("Geometry: %u cylinders, %u heads, %u sectors\n",r.cylinders,r.heads,r.sectors);
 printf("Partitions: %u\n",r.partition_count);
 {
  uint64_t source_bytes=dolly_block_size(source);
  if(base>=source_bytes){
   fprintf(stderr,"WARNING: RDB base outside the image.\n");
  }else{
   DollyCapacityAudit capacity=dolly_capacity_audit(&r,base,source_bytes-base);
   if(capacity.flags&DOLLY_CAPACITY_GEOMETRY_SMALLER)
    fprintf(stderr,"NOTICE: observed image is %" PRIu64
            " bytes larger than RDB geometry; tail is not certified free.\n",
            capacity.extra_bytes);
   if(capacity.flags&DOLLY_CAPACITY_GEOMETRY_LARGER)
    fprintf(stderr,"WARNING: RDB geometry exceeds observed image region by %" PRIu64
            " bytes.\n",capacity.shortfall_bytes);
   if(capacity.flags&DOLLY_CAPACITY_PART_OUTSIDE)
    fprintf(stderr,"WARNING: PART #%u exceeds observed image region.\n",
            capacity.first_outside_partition+1u);
   if(capacity.flags&(DOLLY_CAPACITY_META_OUTSIDE|
                       DOLLY_CAPACITY_PART_PAST_GEOM|
                       DOLLY_CAPACITY_GEOMETRY_UNKNOWN|
                       DOLLY_CAPACITY_OVERFLOW|DOLLY_CAPACITY_INVALID))
    fprintf(stderr,"WARNING: additional RDB geometry/capacity flags 0x%08" PRIX32
            "; see full layout inspector.\n",capacity.flags);
  }
 }
 {
  DollyRdbAudit audit=dolly_rdb_audit(&r,base,dolly_block_size(source)-base);
  if(audit.flags)
   fprintf(stderr,"WARNING: RDB collision audit flags=0x%08" PRIX32
           " (partition indices %u / %u); not safe to modify\n",
           audit.flags,audit.first_partition,audit.second_partition);
 }

 for(i=0;i<r.partition_count;i++){
  DollyPartition *p=&r.partitions[i];
  printf("  %s: PART=%u cylinders=%u..%u start=%" PRIu64 " length=%" PRIu64 " DosType=%08" PRIX32 "\n",
         p->name,p->descriptor_block,p->low_cylinder,p->high_cylinder,p->start_bytes,p->length_bytes,p->dos_type);
  if(p->sectors_per_block!=1)
   fprintf(stderr,"WARNING: %s de_SectorPerBlock=%" PRIu32
           " (expected 1); verify geometry\n",p->name,p->sectors_per_block);
  {
   DollyMaxTransferClass c=dolly_maxtransfer_classify(p->max_transfer_bytes,p->max_transfer_present);
   if(p->max_transfer_present){
    printf("    MaxTransfer: 0x%08" PRIX32 " (%" PRIu32 " bytes) [%s]\n",
           p->max_transfer_bytes,p->max_transfer_bytes,dolly_maxtransfer_class_name(c));
   }else printf("    MaxTransfer: not present [%s]\n",dolly_maxtransfer_class_name(c));
   printf("    Advice: %s\n",dolly_maxtransfer_guidance(c));
  }
 }
 dolly_block_close(source);return 0;
}


int main(int argc,char **argv){
 enum { FROM, OFFSET, BLOCKSIZE, SURVEY, PLAN, CHECK, HISTORY, FIRSTLBA, SECTORS, N };
 static const DollyDosArg spec[N]={
  {"FROM",DOLLY_ARG_REQUIRED},{"OFFSET",0},{"BLOCKSIZE",0},{"SURVEY",DOLLY_ARG_SWITCH},
  {"PLAN",DOLLY_ARG_SWITCH},{"CHECK",DOLLY_ARG_SWITCH},{"HISTORY",DOLLY_ARG_SWITCH},{"FIRSTLBA",DOLLY_ARG_KEYWORD},{"SECTORS",DOLLY_ARG_KEYWORD}
 };
 static const char template[]="FROM/A,OFFSET,BLOCKSIZE/N,SURVEY/S,PLAN/S,CHECK/S,HISTORY/S,FIRSTLBA/K,SECTORS/K";
 if(dolly_dos_is_help(argc-1,argv+1)){puts(template);return 0;}
 if(argc>1 && (!strcmp(argv[1],"--survey") || !strcmp(argv[1],"--plan")))
  return survey_cli(argc,argv,!strcmp(argv[1],"--plan"));
 const char *v[N];
 const char *problem=dolly_dos_parse(argc-1,argv+1,spec,N,v);
 if(problem || (!!v[SURVEY]+!!v[PLAN]+!!v[CHECK]+!!v[HISTORY]>1) ||
    ((v[SURVEY] || v[PLAN] || v[CHECK] || v[HISTORY]) && (v[OFFSET] || v[BLOCKSIZE])) ||
    (!v[SURVEY] && (v[FIRSTLBA] || v[SECTORS]))) {
  fprintf(stderr,"%s Template: %s\n",problem?problem:"Incompatible arguments.",template);
  return 20;
 }
 /* The legacy dispatcher never writes to the strings. */
 char *old[5]={argv[0],NULL,NULL,NULL,NULL};
 int count;
 if(v[SURVEY] || v[PLAN] || v[CHECK] || v[HISTORY]){
  old[1]=v[CHECK]?"CHECK":v[HISTORY]?"HISTORY":v[SURVEY]?"--survey":"--plan";old[2]=(char *)v[FROM];count=3;
  if(v[FIRSTLBA] || v[SECTORS])old[count++]=v[FIRSTLBA]?(char *)v[FIRSTLBA]:"0";
  if(v[SECTORS])old[count++]=(char *)v[SECTORS];
 }else{
  old[1]=(char *)v[FROM];count=2;
  if(v[OFFSET] || v[BLOCKSIZE])old[count++]=v[OFFSET]?(char *)v[OFFSET]:"0";
  if(v[BLOCKSIZE])old[count++]=(char *)v[BLOCKSIZE];
 }
 return (v[SURVEY] || v[PLAN] || v[CHECK] || v[HISTORY])?
     survey_cli(count,old,v[CHECK]?MODE_CHECK:v[HISTORY]?MODE_HISTORY:v[PLAN]?MODE_PLAN:MODE_SURVEY):
     rdb_inspect(count,old);
}
