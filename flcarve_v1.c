#define _FILE_OFFSET_BITS 64
#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/types.h>
#include <getopt.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <stdint.h>
#include <time.h>
#include <zlib.h>

#define FLCARVE_VERSION "1.0.0"
#define HEADER_SIZE 10
#define SIZE_DISK_SECTOR 512
#define CHUNK_SIZE 4096

struct options {
  const char *output_dir;
  const char *image_path;
  int show_help;    /* 1 if -h was given */
  int show_version; /* 1 if -V was given */
};

struct gzip_header {
  uint32_t mtime;
  unsigned char xfl; /* level of compression */
  unsigned char os; /* operating system */
};

enum gzip_status { GZIP_VALID, GZIP_FALSE, GZIP_CUT };

struct gzip_result {
  enum gzip_status status;
  off_t end_offset;
  off_t unpacked_size;
};

void print_usage(FILE *out) {
  fprintf(out, "Usage: flcarve [OPTIONS] -o DIR DISK_IMAGE\n"
                "\n"
                "Recover deleted .gz files from a raw disk image.\n"
                "\n"
                "Options:\n"
                "   -o, --output DIR    Save the recovered files and reports in DIR (required)\n"
                "   -h, --help          Show the help panel\n"
                "   -V, --version       Show the version\n");
}

int parse_args(int argc, char *argv[], struct options *opts) {
  const struct option long_opts[] = {
    { "help",    no_argument, NULL, 'h'},
    { "version", no_argument, NULL, 'V'},
    { "output",  required_argument, NULL, 'o'},
    { 0, 0, 0, 0 }
  };
  
  int c; 
  while ((c = getopt_long(argc, argv, "hVo:", long_opts, NULL)) != -1) {
    switch (c) {
    case 'h':
      opts->show_help = 1;
      break;
    case 'V':
      opts->show_version = 1;
      break;
    case 'o':
      opts->output_dir = optarg;
      break;
    default:
      return -1;
    }
  }

  if (argc - optind == 1) {
    opts->image_path = argv[optind];
  }

  return 0;
}

int open_image(const char *path) {
  int fd = open(path, O_RDONLY);
  if (fd == -1) {
    return -1;
  }
  return fd;
}

int check_image(int fd) {
  struct stat st;

  if (fstat(fd, &st) == -1) {
    return -1;
  }

  if (S_ISREG(st.st_mode) || S_ISBLK(st.st_mode)) { /* Is a regular file or a disk? man 7 inode */
    return 0;
  }

  return -1;
}

off_t image_size(int fd) {
  off_t position = lseek(fd, 0, SEEK_END);
  return position;
}

/* 1 if the header looks like the start of a gzip header */
int is_gzip_header(const unsigned char *header) {
  const unsigned char magic_bytes[] = { 0x1F, 0x8B, 0x08 };
  
  if (memcmp(header, magic_bytes, sizeof(magic_bytes)) == 0 && (header[3] & 0xE0) == 0) {
    return 1;
  }

  return 0;
}

int is_gzip_at(int fd, off_t offset) {
  unsigned char header[HEADER_SIZE];
  
  ssize_t n = pread(fd, header, HEADER_SIZE, offset);
  if (n == -1) {
    return -1;
  } else if (n < HEADER_SIZE) {
    return 0; /* not a gzip, so it keeps searching */ 
  }

  return is_gzip_header(header);
}

/* Looks for the next gzip header from start on. Return 1 if there is one, 0 if there are no more
 * or -1 on a read error */
int find_next_gzip(int fd, off_t size, off_t start, off_t *found_offset) {
  for (off_t offset = start; offset < size; offset += SIZE_DISK_SECTOR) {
    int result = is_gzip_at(fd, offset);

    if (result == -1) {
      return -1;
    }

    if (result == 1) {
      *found_offset = offset;
      return 1;
    }
  }
  return 0;
}


int read_gzip_header(int fd, off_t offset, struct gzip_header *info) {
  unsigned char header[HEADER_SIZE];

  ssize_t n = pread(fd, header, HEADER_SIZE, offset);
  if (n < HEADER_SIZE) {
    return -1;
  }

  info->xfl = header[8];
  info->os = header[9];
  info->mtime = (uint32_t)header[4]
              | (uint32_t)header[5] << 8
              | (uint32_t)header[6] << 16
              | (uint32_t)header[7] << 24;
  return 0;
}

/* Decompresses the gzip at offset to see where it ends and if it is whole. Returns 0 if it 
 * could be checked, going the answer to *gzip */
int check_gzip(int fd, off_t offset, struct gzip_result *gzip) {
  z_stream stream = {0};

  int ret = inflateInit2(&stream, 16 + MAX_WBITS);

  if (ret != Z_OK) {
    return -1;
  }

  unsigned char in[CHUNK_SIZE];
  unsigned char out[CHUNK_SIZE];
  off_t position = offset;

  while (ret == Z_OK) {
    if (stream.avail_in == 0) {
      ssize_t n = pread(fd, in, CHUNK_SIZE, position);
      if (n == -1) {
        inflateEnd(&stream);
        return -1;
      }
      stream.next_in = in;
      stream.avail_in = n;
      position += n;
    }

    stream.next_out = out;
    stream.avail_out = CHUNK_SIZE;
    ret = inflate(&stream, Z_NO_FLUSH);
  }

  gzip->end_offset = offset + stream.total_in;
  gzip->unpacked_size = stream.total_out;

  if (ret == Z_STREAM_END) {
    gzip->status = GZIP_VALID;
  } else if (stream.total_out == 0) {
    gzip->status = GZIP_FALSE;
  } else {
    gzip->status = GZIP_CUT;
  }

  inflateEnd(&stream);

  return 0;
}


int main(int argc, char *argv[]) {

  struct options opts = {0};
  struct gzip_header bytes_info = {0};
  struct gzip_result zlib_info = {0};

  if (parse_args(argc, argv, &opts) != 0) {
    print_usage(stderr);
    return EXIT_FAILURE;
  }

  if (opts.show_help == 1) {
    print_usage(stdout);
    return EXIT_SUCCESS;
  } else if (opts.show_version == 1) {
    fprintf(stdout, "flcarve %s\n", FLCARVE_VERSION);
    return EXIT_SUCCESS;
  }

  if (argc - optind > 1) {
    fprintf(stderr, "You can only pass one disk image to flcarve.\n");
    print_usage(stderr);
    return EXIT_FAILURE;
  } else if (opts.image_path == NULL) {
    fprintf(stderr, "You have to pass one disk image to the tool.\n");
    print_usage(stderr);
    return EXIT_FAILURE;
  } else if (opts.output_dir == NULL) {
    fprintf(stderr, "You can't use the tool without giving the '-o' flag.\n");
    print_usage(stderr);
    return EXIT_FAILURE;
  }

  printf("output_dir: %s\n", opts.output_dir ? opts.output_dir : "(none)");
  printf("image_path: %s\n", opts.image_path ? opts.image_path : "(none)");

  int fd = open_image(opts.image_path);
  if (fd == -1) {
    perror(opts.image_path);
    return EXIT_FAILURE;
  }
 
  int check = check_image(fd);
  if (check == -1) {
    fprintf(stderr, "%s: not a regular file or a block device\n", opts.image_path);
    print_usage(stderr);
    close(fd);
    return EXIT_FAILURE;
  }

  off_t size = image_size(fd);
  if (size == -1) {
    perror(opts.image_path);
    close(fd);
    return EXIT_FAILURE;
  }

  printf("size: %lld\n", (long long)size);

  off_t start = 0;
  off_t found_offset = 0;
  int result = 0;

  while ((result = find_next_gzip(fd, size, start, &found_offset)) == 1) {
    printf("gzip at offset: %lld\n", (long long)found_offset);

    if (read_gzip_header(fd, found_offset, &bytes_info) == -1) {
      perror(opts.image_path);
      close(fd);
      return EXIT_FAILURE;
    }

    if (check_gzip(fd, found_offset, &zlib_info) == -1) {
      perror(opts.image_path);
      close(fd);
      return EXIT_FAILURE;
    }

    printf("    status: %d, end: %lld, unpacked: %lld\n", zlib_info.status, (long long)zlib_info.end_offset, (long long)zlib_info.unpacked_size);

    time_t seconds = bytes_info.mtime;
    struct tm *utc = gmtime(&seconds);

    char date[32];
    strftime(date, sizeof(date), "%Y-%m-%d %H:%M:%S", utc);
    printf("    xfl: %d, os: %d, mtime: %s\n", bytes_info.xfl, bytes_info.os, bytes_info.mtime ? date : "(none)");

    start = found_offset + SIZE_DISK_SECTOR;
  }

  if (result == -1) {
    perror(opts.image_path);
    close(fd);
    return EXIT_FAILURE;
  }

  close(fd);

  return EXIT_SUCCESS;
}
