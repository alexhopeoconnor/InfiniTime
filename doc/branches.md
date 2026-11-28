# ElixirTime branches

`main` is a local mirror of official upstream InfiniTime development. Refresh
it with a fetch and a fast-forward only; record its exact reviewed head in
`elixir-upstream.md`. Synchronizing this mirror does not automatically merge
all upstream features into the product.

`firmware/elixir-time` is the maintained product branch. The corrected baseline
and helper/storage maintenance have been fast-forwarded into it. Release
preparation uses an ordinary `maintenance/release-*` branch in the same
checkout. Only fast-forward the product branch to an accepted candidate after
required source, build, device and battery checks. Preserve unrelated work; do
not force-reset branches.

`research/baseline-validation` retains the historical corrected baseline study
source. `research/ppgv2` retains the experimental estimator and its distinct
recorder protocol; it is parked. `maintenance/study-helper` preserves the
completed helper/storage work. These references remain available without
additional checkouts. No Git worktree is required or authorized.

Use direct host `git commit -S` in the repository for local changes and verify
each new signature. Public pushes, remote tags and releases are separately
authorized actions. A release candidate is not an accepted release until the
recorded physical device and normal-wear battery checks are complete.
