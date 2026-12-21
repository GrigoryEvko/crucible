/* The probe of the patch 0014 of utils/toolchain/gcc/patches, for the BPF
 * compiler of cmake/CrucibleBpf.cmake.  The compile takes -gbtf and the map
 * of the source root to ".".  With the patch, the line information of the
 * object names this file ./cmake/probes/bpf_line_prefix_map.c.  Without it,
 * the name holds the source root. */
int crucible_probe_add_one(int value) { return value + 1; }
