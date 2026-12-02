/**********************************************
 *  Filename: Server.c
 *  Description: Bank server program that handles TCP banking requests.
 *  Author: Chase Bartelt
 *  Date: 12/01/2026
 *  Note: gcc -Wall -Wextra -o Server Server.c
 *        ./Server [port]   (start first)
 *        ./Client [server-IP] [port]   (in a second terminal)
 ***********************************************/
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <limits.h>
#include <stdint.h>
#include <ctype.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <time.h>

// The message size must match Client.c.
#define MAX 256

// Port used when none is given on the command line.
// The default port must match the client's default.
#define DEFAULT_SERVER_PORT 1234

// Files are stored in the directory where the server is started.
#define ACCOUNT_FILE "accounts.txt"
#define ACCOUNT_TEMP "accounts.txt.tmp"
#define LOG_FILE "transactions.log"

// Each account contains its number and balance in cents.
// Whole cents avoid floating-point rounding errors.
typedef struct
{
  int number;
  long long cents;
} Account;

// Dynamically allocated account array, entries in use, and room allocated.
static Account *accounts = NULL;
static size_t account_count = 0;
static size_t account_capacity = 0;

/*
 * Remove surrounding whitespace.
 * Returns a pointer into the original string.
 */
static char *trim(char *text)
{
  while (isspace((unsigned char)*text))
  {
    text++;
  }

  size_t length = strlen(text);

  while (length > 0 && isspace((unsigned char)text[length - 1]))
  {
    text[--length] = '\0';
  }

  return text;
}

/*
 * Convert text to a nonnegative account number.
 * Returns 1 on success and stores the result through number.
 */
static int parse_account(const char *text, int *number)
{
  char *end;
  errno = 0;
  long value = strtol(text, &end, 10);

  if (end == text || *end != '\0' || errno != 0 ||
      value < 0 || value > INT_MAX)
  {
    return 0;
  }

  *number = (int)value;
  return 1;
}

/*
 * Convert text to a TCP port number from 1 to 65535.
 * Returns 1 on success and stores the result through port.
 */
static int parse_port(const char *text, int *port)
{
  char *end;
  errno = 0;
  long value = strtol(text, &end, 10);

  if (end == text || *end != '\0' || errno != 0 ||
      value < 1 || value > 65535)
  {
    return 0;
  }

  *port = (int)value;
  return 1;
}

/*
 * Convert text such as "12", "12.5", or "12.50" to cents.
 * Rejects signs, exponents, more than two decimal places,
 * and amounts too large for a long long.
 */
static int parse_money(const char *text, long long *cents)
{
  long long dollars = 0, fraction = 0;
  int digits = 0, places = 0;

  for (; isdigit((unsigned char)*text); text++, digits++)
  {
    int digit = *text - '0';

    // Keep dollars * 100 within a long long.
    if (dollars > (LLONG_MAX / 100 - digit) / 10)
    {
      return 0;
    }

    dollars = dollars * 10 + digit;
  }

  if (*text == '.')
  {
    for (text++; isdigit((unsigned char)*text); text++, digits++)
    {
      if (++places > 2)
      {
        return 0;
      }

      fraction = fraction * 10 + (*text - '0');
    }
  }

  if (places == 1)
  {
    fraction *= 10;
  }

  if (digits == 0 || *text != '\0' ||
      dollars * 100 > LLONG_MAX - fraction)
  {
    return 0;
  }

  *cents = dollars * 100 + fraction;
  return 1;
}

/*
 * Read a saved balance in dollars.
 * Files saved by the older double-based version may contain values
 * such as 0.10000000000000001, so round those to the nearest cent.
 */
static int parse_saved_balance(const char *text, long long *cents)
{
  if (parse_money(text, cents))
  {
    return 1;
  }

  char *end;
  errno = 0;
  double value = strtod(text, &end);

  // Above 9e16 dollars the cents would not fit in a long long.
  // The range check also rejects NaN and infinity.
  if (end == text || *end != '\0' || errno != 0 ||
      !(value >= 0 && value <= 9e16))
  {
    return 0;
  }

  *cents = (long long)(value * 100.0 + 0.5);
  return 1;
}

/*
 * Find an existing account or create one with a zero balance.
 * Returns NULL if the array cannot grow.
 */
static Account *get_account(int number)
{
  for (size_t i = 0; i < account_count; i++)
  {
    if (accounts[i].number == number)
    {
      return &accounts[i];
    }
  }

  // Double the capacity when full, so adding n accounts
  // reallocates about log2(n) times instead of n times.
  if (account_count == account_capacity)
  {
    size_t new_capacity = account_capacity ? account_capacity * 2 : 16;

    // Prevent the allocation size from overflowing.
    if (new_capacity > SIZE_MAX / sizeof(*accounts))
    {
      return NULL;
    }

    // Keep the original array if realloc fails.
    Account *temp = realloc(accounts, new_capacity * sizeof(*accounts));
    if (temp == NULL)
    {
      return NULL;
    }

    accounts = temp;
    account_capacity = new_capacity;
  }

  accounts[account_count] = (Account){number, 0};

  // Return the new entry and increase the account count.
  return &accounts[account_count++];
}

/*
 * Save all current account balances.
 * Replace the saved file only after the temporary file is written.
 */
static int save_accounts(void)
{
  FILE *file = fopen(ACCOUNT_TEMP, "w");
  if (file == NULL)
  {
    return 0;
  }

  for (size_t i = 0; i < account_count; i++)
  {
    if (fprintf(file, "%d %lld.%02lld\n", accounts[i].number,
                accounts[i].cents / 100, accounts[i].cents % 100) < 0)
    {
      fclose(file);
      return 0;
    }
  }

  return fclose(file) == 0 &&
         rename(ACCOUNT_TEMP, ACCOUNT_FILE) == 0;
}

/*
 * Load saved accounts before accepting clients.
 * A missing file is allowed on the first run.
 */
static int load_accounts(void)
{
  FILE *file = fopen(ACCOUNT_FILE, "r");
  if (file == NULL)
  {
    return errno == ENOENT;
  }

  char number_text[32], balance_text[64];
  int fields;

  while ((fields = fscanf(file, "%31s %63s",
                          number_text, balance_text)) == 2)
  {
    int number;
    long long cents;

    if (!parse_account(number_text, &number) ||
        !parse_saved_balance(balance_text, &cents))
    {
      fclose(file);
      return 0;
    }

    size_t previous_count = account_count;
    Account *entry = get_account(number);

    if (entry == NULL || account_count == previous_count)
    {
      fclose(file);
      return 0;
    }

    entry->cents = cents;
  }

  int ok = fields == EOF && !ferror(file);
  return fclose(file) == 0 && ok;
}

/*
 * Update a balance and save it.
 * Restore the previous balance if saving fails.
 */
static int change_balance(Account *entry, long long change)
{
  long long previous_cents = entry->cents;
  entry->cents += change;

  if (save_accounts())
  {
    return 1;
  }

  entry->cents = previous_cents;
  return 0;
}

/*
 * Receive one complete MAX-byte message.
 * TCP may deliver a message in several pieces.
 */
static int receive_message(int fd, char buffer[MAX + 1])
{
  ssize_t n = recv(fd, buffer, MAX, MSG_WAITALL);

  if (n != MAX)
  {
    return 0;
  }

  buffer[MAX] = '\0';
  return 1;
}

/*
 * Send a zero-padded MAX-byte reply.
 * Returns 1 only if all MAX bytes were sent.
 */
static int send_reply(int fd, const char *text)
{
  char buffer[MAX] = {0};
  snprintf(buffer, sizeof(buffer), "%s", text);

  return send(fd, buffer, MAX, MSG_NOSIGNAL) == MAX;
}

/*
 * Log a transaction to the log file with a timestamp.
 * Returns 1 on success, 0 on failure.
 */
static int log_transaction(const Account *account,
                           const char *action, long long amount)
{
  time_t now = time(NULL);
  if (now == (time_t)-1)
  {
    return 0;
  }

  // ctime() ends with a newline, so the timestamp gets its own line.
  char *timestamp = ctime(&now);
  if (timestamp == NULL)
  {
    return 0;
  }

  FILE *file = fopen(LOG_FILE, "a");
  if (file == NULL)
  {
    return 0;
  }

  int ok = fprintf(file,
                   "%sAccount: %d | Action: %s | Amount: $%lld.%02lld | "
                   "Ending balance: $%lld.%02lld\n",
                   timestamp, account->number, action,
                   amount / 100, amount % 100,
                   account->cents / 100, account->cents % 100) >= 0;

  return fclose(file) == 0 && ok;
}

/*
 * Select an account, then process that client's commands.
 * Returns 1 if exit requests server shutdown, otherwise 0.
 */
static int handle_client(int csock)
{
  char line[MAX + 1], reply[MAX];
  int number;
  int stop_server = 0;

  do
  {
    // The first message selects the account.
    if (!receive_message(csock, line))
    {
      break;
    }

    if (!parse_account(trim(line), &number))
    {
      send_reply(csock, "INVALID: enter a nonnegative account number");
      break;
    }

    size_t previous_count = account_count;
    Account *account = get_account(number);

    if (account == NULL ||
        (account_count > previous_count && !save_accounts()))
    {
      account_count = previous_count;
      send_reply(csock, "ERROR: unable to open or save account");
      break;
    }

    if (!send_reply(csock, "OK"))
    {
      break;
    }

    // Every later message is a command for this account.
    while (receive_message(csock, line))
    {
      char *command = trim(line);
      char *amount_text = command + 1;
      const char *message = "Unknown command. ";

      // Accept full command names and the original w/d shortcuts.
      if (strncmp(command, "withdraw", 8) == 0 &&
          (command[8] == '\0' || isspace((unsigned char)command[8])))
      {
        amount_text = command + 8;
      }
      else if (strncmp(command, "deposit", 7) == 0 &&
               (command[7] == '\0' || isspace((unsigned char)command[7])))
      {
        amount_text = command + 7;
      }

      int withdraw = command[0] == 'w';
      long long amount = 0;
      int quit = 0;

      switch (command[0])
      {
      case 'w':
      case 'd':
        if (!parse_money(trim(amount_text), &amount) || amount <= 0)
        {
          message = "Enter a positive amount with at most 2 decimals. ";
        }
        else if (withdraw && amount > account->cents)
        {
          message = "Not enough funds. ";
        }
        else if (!withdraw && amount > LLONG_MAX - account->cents)
        {
          message = "Amount too large. ";
        }
        else if (!change_balance(account, withdraw ? -amount : amount))
        {
          message = "ERROR: transaction was not saved. ";
        }
        else
        {
          message = withdraw ? "Withdrawal successful. "
                             : "Deposit successful. ";

          // The balance is already saved, so a log failure is only reported.
          if (!log_transaction(account,
                               withdraw ? "Withdrawal" : "Deposit", amount))
          {
            fprintf(stderr, "Warning: could not write %s\n", LOG_FILE);
          }
        }
        break;

      case 'b':
        message = strcmp(command, "b") == 0 ||
                          strcmp(command, "balance") == 0
                      ? ""
                      : "Usage: b or balance. ";
        break;

      case 'e':
        stop_server = strcmp(command, "exit") == 0;
        quit = stop_server;
        message = quit ? "Goodbye. " : "Usage: exit. ";
        break;

      case 'q':
        quit = strcmp(command, "q") == 0 ||
               strcmp(command, "quit") == 0;
        message = quit ? "Goodbye. " : "Usage: q or quit. ";
        break;

      default:
        break;
      }

      snprintf(reply, MAX, "%sBalance: $%lld.%02lld", message,
               account->cents / 100, account->cents % 100);

      printf("Account %d: %s\n", account->number, reply);

      if (!send_reply(csock, reply) || quit)
      {
        break;
      }
    }
  } while (0);

  return stop_server;
}

/*
 * Create, bind, and listen on the server socket.
 * Returns the socket descriptor, or -1 on failure.
 */
static int server_init(int port)
{
  int fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (fd < 0)
  {
    perror("socket");
    return -1;
  }

  int reuse = 1;
  struct sockaddr_in address = {0};
  address.sin_family = AF_INET;
  address.sin_addr.s_addr = htonl(INADDR_ANY);
  address.sin_port = htons(port);

  if (setsockopt(fd, SOL_SOCKET, SO_REUSEADDR,
                 &reuse, sizeof(reuse)) < 0 ||
      bind(fd, (struct sockaddr *)&address, sizeof(address)) < 0 ||
      listen(fd, 5) < 0)
  {
    perror("Server setup");
    close(fd);
    return -1;
  }

  return fd;
}

/*
 * Load accounts, start the server, and handle clients one at a time.
 * Usage: ./Server [port]
 */
int main(int argc, char *argv[])
{
  int mysock = -1;
  int port = DEFAULT_SERVER_PORT;
  int exit_code = 1;

  if (argc > 2)
  {
    fprintf(stderr, "Usage: %s [port]\n", argv[0]);
    return 1;
  }

  if (argc == 2 && !parse_port(argv[1], &port))
  {
    fprintf(stderr, "Invalid port: %s (use 1-65535)\n", argv[1]);
    return 1;
  }

  if (!load_accounts() || (mysock = server_init(port)) < 0)
  {
    free(accounts);
    return 1;
  }

  printf("Server listening on TCP port %d\nLoaded %zu accounts\n",
         port, account_count);

  while (1)
  {
    struct sockaddr_in client_addr;
    socklen_t len = sizeof(client_addr);

    printf("Waiting for a client...\n");

    int csock = accept(
        mysock, (struct sockaddr *)&client_addr, &len);

    if (csock >= 0)
    {
      printf("Connected: %s\n", inet_ntoa(client_addr.sin_addr));
      int stop_server = handle_client(csock);
      close(csock);

      if (stop_server)
      {
        exit_code = 0;
        break;
      }
    }
    else if (errno != EINTR)
    {
      perror("accept");
      break;
    }
  }

  close(mysock);
  free(accounts);
  return exit_code;
}