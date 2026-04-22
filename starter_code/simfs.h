#include <stdio.h>
#include "simfstypes.h"

/* File system operations */
void printfs(char *);
void initfs(char *);

/* File system operations */
void createfile(char *fsname, char *name);
void deletefile(char *fsname, char *name);
void readfile(char *fsname, char *name, int start, int length);
void writefile(char *fsname, char *name, int start, int length);

/* Internal helpers */
FILE *openfs(char *filename, char *mode);
void closefs(FILE *fp);
void read_metadata(FILE *fp, fentry *files, fnode *fnodes);
void write_metadata(FILE *fp, fentry *files, fnode *fnodes);
int  find_fentry(fentry *files, char *name);
int  find_free_fentry(fentry *files);
int  first_data_block(void);
