# PT-26 Bistro performance comparison

Work4 with PT-26 and the local RTXGI comparison build ran on an RTX 3090 at the Bistro startup camera. Both used Native PT at 1920×1080, 1 spp, up to eight bounces, a throughput threshold of 0.01, and transmission enabled. Accumulation and VSync were disabled. Work4 used seed 1. Each renderer uses its own sampling implementation.

Nsight Graphics captured five runs per renderer on the local console. The analysis uses capture-relative frames 121–240. Work4 PT times come from application GPU timestamps. RTXGI PT times come from the ReferencePathTracer range. The upper panel shows the mean and ±1 sample standard deviation at each frame. The lower panel shows sample variance across the five runs with denominator n−1. All five pairs are included.

![Per-frame mean and sample variance of PT GPU time for Work4 and RTXGI](../../images/pt26-bistro-rtxgi-mean-variance.png)

| Metric | Work4 with PT-26 | RTXGI |
| --- | ---: | ---: |
| Mean PT time across five runs and 120 frames | 13.59 ms | 13.01 ms |
| Mean of the 120 per-frame sample variances | 0.95 ms² | 2.22 ms² |

The paired PT median differences (Work4 minus RTXGI) were −1.51, +1.10, +1.21, +1.16, and +0.88 ms. The median paired difference was +1.10 ms. RTXGI led in four of five pairs. Work4 had lower mean per-frame variance in this sample.

In the separate Work4-only comparison, PT-26 improved the PT median and p95 in all five pairs. The median paired reductions were 0.253 ms and 0.307 ms, respectively.

[Per-frame means, sample variances, and standard deviations](pt26-bistro-frame-statistics.csv)
