/* Proposed iPhone layout (draft 1). On an iPhone with Extended Virtual
 * Address Space, the app can map 0x7000000000-0x7f00000000 (probe report,
 * Dec 2026); 0x2fa000000-0xfc0000000 and 0x1000000000-0x7000000000 are held
 * by iOS, and 0x180000000-0x2ec000000 is the system libraries. So everything
 * but Skyrim's own image (0x140000000, free) moves up into that block, each
 * range on its own 16 KB pages (iOS pages are 16 KB: a 4 KB page can't be
 * mapped next to one that must fault). Relative order and sizes as in the
 * "fast" layout of engine/memlayout64.h. The two redist DLLs need rebasing. */
static const ProbeRange probe_ios[] = {
  {0x0140000000ULL, 0x3760000ULL,   "MAPPED",   "skyrimse_image (unchanged)"},
  {0x7e00000000ULL, 0x278000ULL,    "MAPPED",   "redist_d3dx9_42 (rebased)"},
  {0x7e01000000ULL, 0xC000ULL,      "MAPPED",   "redist_x3daudio1_7 (rebased)"},
  {0x7000000000ULL, 0x1010000ULL,   "MAPPED",   "main_stack"},
  {0x7002000000ULL, 0x4000ULL,      "MAPPED",   "main_teb"},
  {0x7003000000ULL, 0x24000ULL,     "MAPPED",   "crt_cells"},
  {0x7004000000ULL, 0x4000ULL,      "MAPPED",   "main_tls_data"},
  {0x7005000000ULL, 0x4000ULL,      "MAPPED",   "process_heap_seed"},
  {0x7005100000ULL, 0xC0000000ULL,  "MAPPED",   "heap_arena"},
  {0x7100000000ULL, 0x200000000ULL, "MAPPED",   "guest_vm"},
  {0x7300000000ULL, 0x10000000ULL,  "MAPPED",   "guest_thread_slots"},
  {0x7310000000ULL, 0x4000000ULL,   "MAPPED",   "thread_stack32_vm"},
  {0x7400000000ULL, 0x100000000ULL, "MAPPED",   "d3d11_map_windows"},
  {0x7600000000ULL, 0x100000ULL,    "DISPATCH", "dispatch_low"},
  {0x7601000000ULL, 0x4000ULL,      "DISPATCH", "import_thunks_low"},
  {0x7601004000ULL, 0x4000ULL,      "MAPPED",   "msvcp140_idcell_island (moved +0x3000)"},
  {0x7601008000ULL, 0x10000ULL,     "DISPATCH", "import_thunks_high (moved +0x6000)"},
  {0x7601100000ULL, 0x4000ULL,      "MAPPED",   "galaxy_error_page"},
  {0x7601104000ULL, 0x11fc000ULL,   "DISPATCH", "dispatch_space (moved +0x3000)"},
  {0x7641000000ULL, 0x4000ULL,      "DISPATCH", "msvcp140_vthunks"},
  {0x7710000000ULL, 0x10000ULL,     "MAPPED",   "dxgi_memory"},
  {0x7720000000ULL, 0x86d0000ULL,   "MAPPED",   "d3d11_memory"},
  {0x7740000000ULL, 0x10000ULL,     "MAPPED",   "input_memory"},
  {0x7750000000ULL, 0x10000ULL,     "MAPPED",   "audio_proxy_memory"},
  {0x7760000000ULL, 0x4000ULL,      "MAPPED",   "bink_handle"},
  {0x7780000000ULL, 0x4000ULL,      "MAPPED",   "kernel_misc_page"},
  {0x7790000000ULL, 0x4000ULL,      "MAPPED",   "ws2_scratch"},
  {0x77a0000000ULL, 0xC000ULL,      "MAPPED",   "tm_cells"},
  {0x77b0000000ULL, 0x4000ULL,      "MAPPED",   "errno_cells"},
  {0x77c0000000ULL, 0x4000ULL,      "MAPPED",   "msvcp140_data"},
  {0x7800000000ULL, 0x4000ULL,      "TOKEN",    "tokens_windows_hooks"},
  {0x7900000000ULL, 0x4000ULL,      "TOKEN",    "tokens_winhttp"},
  {0x7910000000ULL, 0x4000ULL,      "TOKEN",    "tokens_hid_sets"},
  {0x7920000000ULL, 0x4000ULL,      "TOKEN",    "tokens_audio_backend"},
};
