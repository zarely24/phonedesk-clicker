#pragma once
// The board's own ID, from its chip (factory MAC): "PD-3F7A" short form, shown in the setup Wi-Fi name,
// on its USB serial number and on the iPhone's PhoneDesk page; the full 12-hex form goes to the server.
void board_id_full(char out[13]);
void board_id_short(char out[8]);
