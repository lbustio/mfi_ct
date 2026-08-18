# Exact long-MFI validation

Controlled transactional cases produced four MFIs at each target length and a
mixed case with four short and four length-20 MFIs. The indexed and exhaustive
linear modes reported the same MFI collections in the validated executions.

| Case | Maximum DFS depth | Fully indexed MFIs | Overflow MFIs | Indexed/linear SHA-256 |
|---|---:|---:|---:|---|
| length 16 | 16 | 0 | 4 | `C0F578BC747592E700FC324EE435B94385F8541A6033C219A6EA8A3AAD317DC5` |
| length 20 | 20 | 0 | 4 | `35A7CD9C8DCEB1DE2AD089352187AA30F45347149F2EA244E2805DD7C9BDDDF6` |
| length 30 | 30 | 0 | 4 | `0838A4806635AE6E918AB649297F7B5D37480C496429B88FD94B6777D5B2A277` |
| mixed 5/20 | 20 | 4 | 4 | `61A930E309C59B430F41E0E6726EBF74CC5900BEFEBFF16E613BACC1518AECBB` |

The supplied `data/mixed_short_long_smoke.dat` is a smaller, independently
executable smoke test. At relative support 0.25 it produces four MFIs, reaches
depth 20, sends two MFIs through full indexing and two through overflow, and
gives the following identical indexed/linear output hash:

```text
B2E036C918C583C76160C38066AFB6224A7C3BDB743A4C829935C48E352B7ED9
```

For every candidate, indexed mode checks the hash bucket and then every
applicable overflow MFI. Consequently, an empty bucket cannot accept a subset
of a stored long MFI.
