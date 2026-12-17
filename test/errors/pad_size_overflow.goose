// error: padding exceeds the 2^48 byte limit
struct Packet { tag: u8, pad 18446744073709551615, value: u32 }
