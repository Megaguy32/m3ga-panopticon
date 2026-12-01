// The application starts in the Rust core, which reads the command line and
// hands over to cpp_run_kirigami_app() in bridge.cpp.
extern "C" int panopticon_main(int argc, char **argv);

int main(int argc, char **argv)
{
    return panopticon_main(argc, argv);
}
