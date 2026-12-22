#define _FILE_OFFSET_BITS 64
#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/types.h>
#include <getopt.h>
#include <fcntl.h>

#define FLCARVE_VERSION "1.0.0"

struct options {
  const char *output_dir;
  const char *image_path;
  int show_help;    /* 1 if -h was given */
  int show_version; /* 1 if -V was given */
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

int main(int argc, char *argv[]) {

  struct options opts = {0};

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

  return EXIT_SUCCESS;
}
