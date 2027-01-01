#ifndef TESTS_JOYBUS_H
#define TESTS_JOYBUS_H
#include <stddef.h>
#define JOYBUS_IDENTIFIER_CART_EEPROM_4KBIT 0x0080
#define JOYBUS_IDENTIFIER_CART_EEPROM_16KBIT 0x00C0
void joybus_exec_cmd (int port, size_t send_len, size_t recv_len, const void *send, void *recv);
#endif
