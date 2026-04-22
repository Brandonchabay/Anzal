/* This file contains functions that are not part of the visible interface.
 * So they are essentially helper functions.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "simfs.h"

/* Internal helper functions first.
 */

FILE *
openfs(char *filename, char *mode)
{
    FILE *fp;
    if((fp = fopen(filename, mode)) == NULL) {
        perror("openfs");
        exit(1);
    }
    return fp;
}

void
closefs(FILE *fp)
{
    if(fclose(fp) != 0) {
        perror("closefs");
        exit(1);
    }
}

/* ---- Metadata helpers ---- */

int
first_data_block(void)
{
    int bytes_used = sizeof(fentry) * MAXFILES + sizeof(fnode) * MAXBLOCKS;
    return (bytes_used + BLOCKSIZE - 1) / BLOCKSIZE;
}

void
read_metadata(FILE *fp, fentry *files, fnode *fnodes)
{
    int bytes_used = sizeof(fentry) * MAXFILES + sizeof(fnode) * MAXBLOCKS;
    int pad = (BLOCKSIZE - (bytes_used % BLOCKSIZE)) % BLOCKSIZE;

    if (fseek(fp, 0, SEEK_SET) != 0) {
        fprintf(stderr, "read_metadata: fseek failed\n");
        exit(1);
    }
    if ((int)fread(files, sizeof(fentry), MAXFILES, fp) < MAXFILES) {
        fprintf(stderr, "read_metadata: could not read file entries\n");
        exit(1);
    }
    if ((int)fread(fnodes, sizeof(fnode), MAXBLOCKS, fp) < MAXBLOCKS) {
        fprintf(stderr, "read_metadata: could not read fnodes\n");
        exit(1);
    }
    if (pad > 0 && fseek(fp, pad, SEEK_CUR) != 0) {
        fprintf(stderr, "read_metadata: fseek padding failed\n");
        exit(1);
    }
}

void
write_metadata(FILE *fp, fentry *files, fnode *fnodes)
{
    if (fseek(fp, 0, SEEK_SET) != 0) {
        fprintf(stderr, "write_metadata: fseek failed\n");
        exit(1);
    }
    if ((int)fwrite(files, sizeof(fentry), MAXFILES, fp) < MAXFILES) {
        fprintf(stderr, "write_metadata: could not write file entries\n");
        exit(1);
    }
    if ((int)fwrite(fnodes, sizeof(fnode), MAXBLOCKS, fp) < MAXBLOCKS) {
        fprintf(stderr, "write_metadata: could not write fnodes\n");
        exit(1);
    }
}

int
find_fentry(fentry *files, char *name)
{
    int i;
    for (i = 0; i < MAXFILES; i++) {
        if (files[i].name[0] != '\0' && strncmp(files[i].name, name, 12) == 0)
            return i;
    }
    return -1;
}

int
find_free_fentry(fentry *files)
{
    int i;
    for (i = 0; i < MAXFILES; i++) {
        if (files[i].name[0] == '\0')
            return i;
    }
    return -1;
}

/* ---- File system operations ---- */

void
createfile(char *fsname, char *name)
{
    fentry files[MAXFILES];
    fnode  fnodes[MAXBLOCKS];
    int    slot;

    if (strlen(name) > 11) {
        fprintf(stderr, "createfile: name '%s' exceeds 11 characters\n", name);
        exit(1);
    }

    FILE *fp = openfs(fsname, "r+");
    read_metadata(fp, files, fnodes);

    if (find_fentry(files, name) != -1) {
        fprintf(stderr, "createfile: file '%s' already exists\n", name);
        closefs(fp);
        exit(1);
    }

    slot = find_free_fentry(files);
    if (slot == -1) {
        fprintf(stderr, "createfile: no free file entries available\n");
        closefs(fp);
        exit(1);
    }

    strncpy(files[slot].name, name, 12);
    files[slot].size = 0;
    files[slot].firstblock = -1;

    write_metadata(fp, files, fnodes);
    closefs(fp);
}

void
deletefile(char *fsname, char *name)
{
    fentry files[MAXFILES];
    fnode  fnodes[MAXBLOCKS];
    char   zerobuf[BLOCKSIZE];
    short  cur, next;
    int    idx;

    memset(zerobuf, 0, BLOCKSIZE);

    FILE *fp = openfs(fsname, "r+");
    read_metadata(fp, files, fnodes);

    idx = find_fentry(files, name);
    if (idx == -1) {
        fprintf(stderr, "deletefile: file '%s' not found\n", name);
        closefs(fp);
        exit(1);
    }

    cur = files[idx].firstblock;
    while (cur != -1) {
        next = fnodes[cur].nextblock;
        if (fseek(fp, (long)cur * BLOCKSIZE, SEEK_SET) != 0) {
            fprintf(stderr, "deletefile: fseek failed\n");
            closefs(fp);
            exit(1);
        }
        if (fwrite(zerobuf, BLOCKSIZE, 1, fp) < 1) {
            fprintf(stderr, "deletefile: fwrite failed\n");
            closefs(fp);
            exit(1);
        }
        fnodes[cur].blockindex = -cur;
        fnodes[cur].nextblock = -1;
        cur = next;
    }

    files[idx].name[0] = '\0';
    files[idx].size = 0;
    files[idx].firstblock = -1;

    write_metadata(fp, files, fnodes);
    closefs(fp);
}

void
readfile(char *fsname, char *name, int start, int length)
{
    fentry files[MAXFILES];
    fnode  fnodes[MAXBLOCKS];
    char   block_buf[BLOCKSIZE];
    int    idx, fsize, skip, remaining, to_read;
    int    byte_in_block;
    short  cur;

    if (start < 0 || length < 0) {
        fprintf(stderr, "readfile: start and length must be non-negative\n");
        exit(1);
    }

    FILE *fp = openfs(fsname, "r");
    read_metadata(fp, files, fnodes);

    idx = find_fentry(files, name);
    if (idx == -1) {
        fprintf(stderr, "readfile: file '%s' not found\n", name);
        closefs(fp);
        exit(1);
    }

    fsize = (int)files[idx].size;

    if (start >= fsize) {
        fprintf(stderr, "readfile: start %d is at or beyond end of file (size %d)\n",
                start, fsize);
        closefs(fp);
        exit(1);
    }
    if (start + length > fsize) {
        fprintf(stderr, "readfile: request extends beyond end of file (size %d)\n", fsize);
        closefs(fp);
        exit(1);
    }

    skip = start / BLOCKSIZE;
    byte_in_block = start % BLOCKSIZE;
    cur = files[idx].firstblock;
    for (int i = 0; i < skip; i++)
        cur = fnodes[cur].nextblock;

    remaining = length;
    while (remaining > 0 && cur != -1) {
        if (fseek(fp, (long)cur * BLOCKSIZE, SEEK_SET) != 0) {
            fprintf(stderr, "readfile: fseek failed\n");
            closefs(fp);
            exit(1);
        }
        if (fread(block_buf, BLOCKSIZE, 1, fp) < 1) {
            fprintf(stderr, "readfile: fread failed\n");
            closefs(fp);
            exit(1);
        }
        to_read = BLOCKSIZE - byte_in_block;
        if (to_read > remaining)
            to_read = remaining;
        if (fwrite(block_buf + byte_in_block, 1, to_read, stdout) < (size_t)to_read) {
            fprintf(stderr, "readfile: fwrite to stdout failed\n");
            closefs(fp);
            exit(1);
        }
        remaining -= to_read;
        byte_in_block = 0;
        cur = fnodes[cur].nextblock;
    }

    closefs(fp);
}

void
writefile(char *fsname, char *name, int start, int length)
{
    fentry files[MAXFILES];
    fnode  fnodes[MAXBLOCKS];
    char   block_buf[BLOCKSIZE];
    char  *stdin_buf;
    int    free_indices[MAXBLOCKS];
    int    free_count = 0;
    int    idx, fsize, new_size, cur_blocks, needed_blocks, blocks_to_alloc;
    int    block_num, byte_in_block, remaining, buf_offset, new_alloc_idx;
    short  cur, prev;

    if (start < 0 || length < 0) {
        fprintf(stderr, "writefile: start and length must be non-negative\n");
        exit(1);
    }

    FILE *fp = openfs(fsname, "r+");
    read_metadata(fp, files, fnodes);

    idx = find_fentry(files, name);
    if (idx == -1) {
        fprintf(stderr, "writefile: file '%s' not found\n", name);
        closefs(fp);
        exit(1);
    }

    fsize = (int)files[idx].size;

    if (start > fsize) {
        fprintf(stderr, "writefile: start %d creates a gap (file size %d)\n",
                start, fsize);
        closefs(fp);
        exit(1);
    }

    new_size      = (start + length > fsize) ? start + length : fsize;
    cur_blocks    = (fsize > 0)     ? (fsize     + BLOCKSIZE - 1) / BLOCKSIZE : 0;
    needed_blocks = (new_size > 0)  ? (new_size  + BLOCKSIZE - 1) / BLOCKSIZE : 0;
    blocks_to_alloc = needed_blocks - cur_blocks;

    for (int i = first_data_block(); i < MAXBLOCKS; i++) {
        if (fnodes[i].blockindex < 0)
            free_indices[free_count++] = i;
    }
    if (free_count < blocks_to_alloc) {
        fprintf(stderr, "writefile: not enough free blocks (need %d, have %d)\n",
                blocks_to_alloc, free_count);
        closefs(fp);
        exit(1);
    }

    if (length > 0) {
        stdin_buf = malloc(length);
        if (stdin_buf == NULL) {
            fprintf(stderr, "writefile: malloc failed\n");
            closefs(fp);
            exit(1);
        }
        if ((int)fread(stdin_buf, 1, length, stdin) < length) {
            fprintf(stderr, "writefile: could not read %d bytes from stdin\n", length);
            free(stdin_buf);
            closefs(fp);
            exit(1);
        }
    } else {
        stdin_buf = NULL;
    }

    /* Navigate to the block containing byte 'start' */
    block_num     = start / BLOCKSIZE;
    byte_in_block = start % BLOCKSIZE;
    prev = -1;
    cur  = files[idx].firstblock;
    for (int i = 0; i < block_num && cur != -1; i++) {
        prev = cur;
        cur  = fnodes[cur].nextblock;
    }

    remaining    = length;
    buf_offset   = 0;
    new_alloc_idx = 0;

    while (remaining > 0) {
        int to_write;

        if (cur == -1) {
            int new_blk = free_indices[new_alloc_idx++];
            memset(block_buf, 0, BLOCKSIZE);
            fnodes[new_blk].blockindex = (short)new_blk;
            fnodes[new_blk].nextblock  = -1;
            if (prev == -1)
                files[idx].firstblock = (short)new_blk;
            else
                fnodes[prev].nextblock = (short)new_blk;
            cur = (short)new_blk;
        } else {
            if (fseek(fp, (long)cur * BLOCKSIZE, SEEK_SET) != 0) {
                fprintf(stderr, "writefile: fseek failed\n");
                free(stdin_buf);
                closefs(fp);
                exit(1);
            }
            if (fread(block_buf, BLOCKSIZE, 1, fp) < 1) {
                fprintf(stderr, "writefile: fread block failed\n");
                free(stdin_buf);
                closefs(fp);
                exit(1);
            }
        }

        to_write = BLOCKSIZE - byte_in_block;
        if (to_write > remaining)
            to_write = remaining;

        memcpy(block_buf + byte_in_block, stdin_buf + buf_offset, to_write);
        buf_offset += to_write;
        remaining  -= to_write;

        if (fseek(fp, (long)cur * BLOCKSIZE, SEEK_SET) != 0) {
            fprintf(stderr, "writefile: fseek failed before write\n");
            free(stdin_buf);
            closefs(fp);
            exit(1);
        }
        if (fwrite(block_buf, BLOCKSIZE, 1, fp) < 1) {
            fprintf(stderr, "writefile: fwrite block failed\n");
            free(stdin_buf);
            closefs(fp);
            exit(1);
        }

        byte_in_block = 0;
        prev = cur;
        cur  = fnodes[cur].nextblock;
    }

    files[idx].size = (unsigned short)new_size;
    write_metadata(fp, files, fnodes);

    free(stdin_buf);
    closefs(fp);
}
