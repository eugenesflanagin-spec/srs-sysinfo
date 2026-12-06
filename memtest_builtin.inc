/* memtest_builtin.inc - the five built-in Memory Test profiles, written as .srsmt text and read by the same parser as a
 * user's file (memtest_profile.c includes this once). Standard is exactly spec 6.2; the other four follow the rows of 6.2
 * (their step lists and Time % are tuned against the measured ETA, t_builtin_estimates).
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */

static const struct { const char *id, *text; } mtp_builtin_tab[] = {
{ "quick",
  "; SRS Memory Test profile: Quick\n"
  "[Profile]\nFormat=srs-memtest-1\nName=Quick\nAuthor=SRS\n"
  "Description=Did it even boot right? About 1-2 min on 20 GB: address lines, stuck bits, random data and full-speed moves.\n"
  "Cycles=1\nTime=100\nWorkers=0\nSequence=0,1,2,3\n"
  "[Memory]\nPerWorkerMaxMB=0\nHeadroomMB=0\nLockGranMB=0\nLock=1\nHugePages=1\n"
  "[Step0]\nTest=own-address\nTime=100\nSeed=0x1E5F0000A001\n"
  "[Step1]\nTest=walking\nTime=100\n"
  "[Step2]\nTest=random\nTime=100\nSeed=0x1E5F0000A002\n"
  "[Step3]\nTest=wide-move\nTime=100\n" },
{ "light",
  "; SRS Memory Test profile: Light\n"
  "[Profile]\nFormat=srs-memtest-1\nName=Light\nAuthor=SRS\n"
  "Description=A quick screen between tuning steps. About 3 min on 20 GB, with a short refresh hold (2 x 20 s).\n"
  "Cycles=1\nTime=100\nWorkers=0\nSequence=0,1,2,3,4,5\n"
  "[Memory]\nPerWorkerMaxMB=0\nHeadroomMB=0\nLockGranMB=0\nLock=1\nHugePages=1\n"
  "[Step0]\nTest=own-address\nTime=100\nSeed=0x1E5F0000B001\n"
  "[Step1]\nTest=random\nTime=100\nSeed=0x1E5F0000B002\n"
  "[Step2]\nTest=block-move\nTime=100\nShift=0\n"
  "[Step3]\nTest=wide-move\nTime=100\n"
  "[Step4]\nTest=scatter\nTime=100\nSeed=0x1E5F0000B003\n"
  "[Step5]\nTest=fade\nTime=100\nWait=20\nPattern=0x5555555555555555\n" },
{ "standard",
  "; SRS Memory Test profile: Standard (spec 6.2)\n"
  "[Profile]\nFormat=srs-memtest-1\nName=Standard\nAuthor=SRS\n"
  "Description=The everyday check: about 8 min on 20 GB. Same shape as TestMem5's Default.\n"
  "Cycles=3\nTime=100\nWorkers=0\nSequence=1,2,3,4,5,1,0\n"
  "[Memory]\nPerWorkerMaxMB=0\nHeadroomMB=0\nLockGranMB=0\nLock=1\nHugePages=1\n"
  "[Step0]\nTest=fade\nTime=100\nWait=30\nPattern=0x5555555555555555\n"
  "[Step1]\nTest=random\nTime=100\nChunkMB=16\nSeed=0x1E5F0000ABCD\n"
  "[Step2]\nTest=random-inv\nTime=100\nChunkMB=32\nSeed=0x1E5F0000ABCE\n"
  "[Step3]\nTest=block-move\nTime=100\nShift=0\n"
  "[Step4]\nTest=wide-move\nTime=100\n"
  "[Step5]\nTest=block-move\nTime=100\nShift=512\n" },
{ "heavy",
  "; SRS Memory Test profile: Heavy\n"
  "[Profile]\nFormat=srs-memtest-1\nName=Heavy\nAuthor=SRS\n"
  "Description=Before calling settings stable. All 12 tests, chunk sizes from 1 MB to the whole area, random data between the moves, refresh hold 2 x 60 s.\n"
  "Cycles=3\nTime=500\nWorkers=0\nSequence=0,1,2,3,4,5,7,5,8,5,6,9,10,5,11\n"
  "[Memory]\nPerWorkerMaxMB=0\nHeadroomMB=0\nLockGranMB=0\nLock=1\nHugePages=1\n"
  "[Step0]\nTest=own-address\nTime=100\nSeed=0x1E5F0000C000\n"
  "[Step1]\nTest=walking\nTime=100\nChunkMB=1\n"
  "[Step2]\nTest=pattern\nTime=100\nChunkMB=4\nPattern=0xAAAAAAAAAAAAAAAA\n"
  "[Step3]\nTest=march\nTime=100\nChunkMB=8\nPattern=0x0000000000000000\n"
  "[Step4]\nTest=moving-inv\nTime=100\nChunkMB=16\nRounds=4\n"
  "[Step5]\nTest=random\nTime=100\nChunkMB=32\nSeed=0x1E5F0000C005\n"
  "[Step6]\nTest=random-inv\nTime=100\nChunkMB=64\nSeed=0x1E5F0000C006\n"
  "[Step7]\nTest=block-move\nTime=100\nChunkMB=128\nShift=0\n"
  "[Step8]\nTest=wide-move\nTime=100\nShift=512\n"
  "[Step9]\nTest=scatter\nTime=100\nChunkMB=256\nSeed=0x1E5F0000C009\n"
  "[Step10]\nTest=stride\nTime=100\nStride=6\n"
  "[Step11]\nTest=fade\nTime=100\nWait=60\nPattern=0x5555555555555555\n" },
{ "extreme",
  "; SRS Memory Test profile: Extreme\n"
  "[Profile]\nFormat=srs-memtest-1\nName=Extreme\nAuthor=SRS\n"
  "Description=Overnight sign-off, 4-5 h. All 12 tests, cross-check on, refresh hold 2 x 120 s, wide-move at every vector width.\n"
  "Cycles=6\nTime=1500\nWorkers=0\nSequence=0,1,2,3,4,5,6,7,8,9,10,13,11,12,14\n"
  "[Memory]\nPerWorkerMaxMB=0\nHeadroomMB=0\nLockGranMB=0\nLock=1\nHugePages=1\n"
  "[Step0]\nTest=own-address\nTime=100\nSeed=0x1E5F0000D000\n"
  "[Step1]\nTest=walking\nTime=100\n"
  "[Step2]\nTest=pattern\nTime=100\nPattern=0xAAAAAAAAAAAAAAAA\n"
  "[Step3]\nTest=march\nTime=100\nPattern=0x0000000000000000\n"
  "[Step4]\nTest=moving-inv\nTime=100\nRounds=4\n"
  "[Step5]\nTest=random\nTime=100\nSeed=0x1E5F0000D005\nCrossCheck=1\n"
  "[Step6]\nTest=random-inv\nTime=100\nSeed=0x1E5F0000D006\n"
  "[Step7]\nTest=block-move\nTime=100\nShift=0\n"
  "[Step8]\nTest=wide-move\nTime=100\nISA=sse2\n"
  "[Step9]\nTest=wide-move\nTime=100\nISA=avx2\nShift=512\n"
  "[Step10]\nTest=wide-move\nTime=100\nISA=avx512\n"
  "[Step11]\nTest=scatter\nTime=100\nSeed=0x1E5F0000D00B\n"
  "[Step12]\nTest=stride\nTime=100\nStride=6\n"
  "[Step13]\nTest=random\nTime=100\nSeed=0x1E5F0000D00D\nCrossCheck=1\n"
  "[Step14]\nTest=fade\nTime=100\nWait=120\nPattern=0x5555555555555555\n" },
};
