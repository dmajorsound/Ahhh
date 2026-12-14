// ahhtools - the test tools of Ahh! in one program, so the generated engine is compiled only once:
//   ahhtools shot ...   offscreen screenshot (Shot.cpp)
//   ahhtools perf ...   CPU load per block (Perf.cpp)
//   ahhtools hot  ...   distortion with a hot input (Hot.cpp)
//   ahhtools render ... one sound reference case (Render.cpp, compared by test/golden.py)
#include <cstdio>
#include <cstring>
int shot_main(int argc, char** argv);
int perf_main(int argc, char** argv);
int hot_main(int argc, char** argv);
int render_main(int argc, char** argv);
int main(int argc, char** argv) {
    if (argc >= 2) {
        // the tool name is dropped: each tool sees its own arguments from argv[1] on, as a program of its own would
        if (!std::strcmp(argv[1], "shot")) return shot_main(argc - 1, argv + 1);
        if (!std::strcmp(argv[1], "perf")) return perf_main(argc - 1, argv + 1);
        if (!std::strcmp(argv[1], "hot")) return hot_main(argc - 1, argv + 1);
        if (!std::strcmp(argv[1], "render")) return render_main(argc - 1, argv + 1);
    }
    std::printf("usage: ahhtools shot|perf|hot|render ...\n");
    return 1;
}
