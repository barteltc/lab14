# Lab 14 TCP Banking Application

**Chase Bartelt - CPE2600**

A C client/server banking application using TCP sockets. The client selects an account and requests deposits, withdrawals, or balance checks. New accounts start at $0.00. The server rejects withdrawals that exceed the available balance.

## Build

Requires Ubuntu/Linux, GCC, and GNU Make.

```bash
make
```

Remove compiled programs and object files with `make clean`. Saved account data and transaction logs are preserved.

## Run

Start the server in one terminal:

```bash
./Server
```

Start the client in a second terminal:

```bash
./Client
```

The default connection is `127.0.0.1:1234`. Optional arguments are `./Server [port]` and `./Client [server-IP] [port]`. The client accepts an IPv4 address.

## Commands

| Command | Action |
| --- | --- |
| `deposit 100.00` or `d 100.00` | Deposit money |
| `withdraw 25.00` or `w 25.00` | Withdraw money |
| `balance` or `b` | Display the balance |
| `exit` | Close both the client and server |
| `quit` or `q` | Close only the client |

Amounts must be positive with at most two decimal places.

## Saved files

- `accounts.txt` stores account balances between server runs.
- `transactions.log` records successful deposits and withdrawals with the timestamp, account number, action, amount, and ending balance.

Both files are created in the directory where the server is started. Money is stored internally as whole cents.
