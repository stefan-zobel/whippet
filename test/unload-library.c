// A library with writable data, which test-platform-windows.c loads and
// unloads while another thread visits global roots.

int unload_data[65536] = {1};

__declspec(dllexport) int unload_get(int i) {
  return unload_data[i];
}
