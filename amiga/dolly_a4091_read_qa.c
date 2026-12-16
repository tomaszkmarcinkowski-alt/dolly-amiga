/* Private WinUAE probe. No write, format, flush or SCSI-direct command. */
#include <exec/io.h>
#include <exec/memory.h>
#include <proto/exec.h>
#include <stdio.h>
#include <string.h>

enum { SECTOR_SIZE = 512, PARTITION_LBA = 16 };

static int read_tag(struct IOStdReq *io, ULONG lba, const char tag[4],
                    unsigned char *sector)
{
    memset(sector, 0, SECTOR_SIZE);
    io->io_Command = CMD_READ;
    io->io_Offset = lba * SECTOR_SIZE;
    io->io_Data = sector;
    io->io_Length = SECTOR_SIZE;
    io->io_Actual = 0;
    const int err = DoIO((struct IORequest *)io);
    printf("read LBA=%lu rc=%d actual=%lu tag=%02x%02x%02x%02x\n",
           lba, err, io->io_Actual, (unsigned)sector[0], (unsigned)sector[1],
           (unsigned)sector[2], (unsigned)sector[3]);
    return !err && io->io_Actual == SECTOR_SIZE && !memcmp(sector, tag, 4);
}

int main(int argc, char **argv)
{
    if (argc != 2 || !argv[1][0] || argv[1][1] ||
        argv[1][0] < '0' || argv[1][0] > '6') {
        puts("usage: dolly-a4091-read-qa <disposable SCSI target 0-6>");
        return 20;
    }
    const ULONG unit = (ULONG)(argv[1][0] - '0');
    struct MsgPort *port = CreateMsgPort();
    struct IOStdReq *io = port ? (void *)CreateIORequest(port, sizeof(*io)) : NULL;
    unsigned char *sector = AllocMem(SECTOR_SIZE, MEMF_CHIP | MEMF_CLEAR);
    int ok = 0;
    if (io && sector) {
        const int opened = OpenDevice((CONST_STRPTR)"a4091.device", unit,
                                      (struct IORequest *)io, 0);
        printf("a4091.device unit=%lu open=%d\n", unit, opened);
        if (!opened) {
            printf("driver=%u.%u\n", (unsigned)io->io_Device->dd_Library.lib_Version,
                   (unsigned)io->io_Device->dd_Library.lib_Revision);
            const int rdb = read_tag(io, 0, "RDSK", sector);
            const int partition = read_tag(io, PARTITION_LBA, "DOS\1", sector);
            ok = rdb && partition;
            CloseDevice((struct IORequest *)io);
        }
    }
    if (sector) FreeMem(sector, SECTOR_SIZE);
    if (io) DeleteIORequest((struct IORequest *)io);
    if (port) DeleteMsgPort(port);
    puts(ok ? "A4091_READ_QA PASS" : "A4091_READ_QA FAIL");
    return ok ? 0 : 20;
}
