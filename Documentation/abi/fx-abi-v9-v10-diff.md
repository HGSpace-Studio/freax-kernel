# FX ABI v1 -> v2 diff

old major.minor: 1.9
new major.minor: 1.10

## Constants

added: 4, removed: 0, changed: 1

- add `FREAX_NF_ACCEPT` = 0
- add `FREAX_NF_ANY` = 0
- add `FREAX_NF_DROP` = 1
- add `FX_netfilter` = 1345
- change `FREAX_ABI_MINOR`: 9 -> 10

## Structs

added: 1, removed: 0, changed: 0

- add `freax_netfilter_rule` (6 fields)
