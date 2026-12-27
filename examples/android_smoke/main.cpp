import std;

extern "C" int cgui_android_smoke_run();

int main() {
    const int rc = cgui_android_smoke_run();
    if (rc == 0) {
        std::puts("cgui_android_smoke: PASS");
    } else {
        std::printf("cgui_android_smoke: FAIL (code=%d)\n", rc);
    }
    return rc;
}
