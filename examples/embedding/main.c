#include <rook/embed.h>
#include <stdio.h>

static CvValue award(CvContext* ctx, const CvValue* args, int count, void* user) {
    (void)ctx;
    if (count != 1 || args[0].tag != CV_INT) return cv_void();
    int* score = user;
    *score += (int)args[0].i;
    return cv_int(*score);
}

int main(int argc, char** argv) {
    if (argc != 2) {
        fprintf(stderr, "Usage: host level.rbc\n");
        return 1;
    }
    int score = 0;
    CvBinding bindings[] = {{"award", award, &score}};
    CvHost host = {0};
    host.bindings = bindings;
    host.count = 1;
    host.instruction_limit = 10000;
    char error[512];
    int result;
    if (cv_run_file(argv[1], &host, &result, error, sizeof(error))) {
        fprintf(stderr, "%s\n", error);
        return 1;
    }
    printf("Host score: %d\n", score);
    return result;
}
