// The unit of test_compute_vit that holds the ops of one compiled iteration:
// the attention, and the feed-forward block with the head.  This file includes
// the files of these ops by name.  test_compute_vit.cpp includes the file of
// the reference pass.  One unit of them all compiles for too long
// (misc/GUIDE.md section XV, the rules 5 and 6).

#include "test_compute_vit_attention.cpp"
#include "test_compute_vit_head.cpp"
