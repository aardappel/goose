// error: padding exceeds the 2^48 byte limit
enum E { Large { pad 281474976710657 }, Small }
