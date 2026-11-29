# mmpork Stage 1 startup AOT budget experiment

The v53 working tree at HEAD f1c844dd09db313f639000fbb5112b6aa1e6ff6e was the baseline. Only mmpork boot used a visit limit of 32768 instead of 24576. State-load behavior and arena reserve were unchanged. Both PPC runners passed (851664 SH3 cases and 24 EPIC12 checks). The standalone diagnostic hash was 7ad82655e1aae37457e9be490db6454d1947183e391064d2bcabf075a2938a60.

Xbox 360, 14000 autoplay frames, 13939 eligible. v53 to v54: drops 24 to 21, worst 20.388 to 22.138 ms. Frame 965 compiled 38 to 19 blocks but took 1.750 ms longer. Frame 1817 took 18.775 then 19.196 ms. Arena occupancy after boot rose from 6457212 to 7980720 PPC words. Larger breadth-first traversal did not fix either CPU spike. Source and standalone image restored to v53. One run per version; the count difference is not a repeatability result.

Host evidence: /tmp/v54-sh3_ppc.txt and /tmp/v54-epic12_gpu.txt. Console evidence: /tmp/v53-14k-cv1000-gpu.log and /tmp/v54-14k-cv1000-gpu.log; select the last review build section. Isolated experiment patch: /tmp/v54-only.patch.
