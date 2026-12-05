# X Coin 1.0.29

Heavy wallet only. Consensus unchanged.

The producer recovers automatically after downtime. Block templates stay inside their lottery slot, and catch-up after a gap is paced (one block every two seconds) until the chain is back in real time. Everything else is unchanged from 1.0.28.

Package with `package-xcoin-1.0.29.yml`. Do not deploy from this change.
