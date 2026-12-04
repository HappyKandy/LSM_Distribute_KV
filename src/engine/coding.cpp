#include "engine/coding.h"

namespace minikv {

void PutVarint32(std::string* dst, uint32_t v) {
  char buf[5];
  char* ptr = buf;
  while (v >= 0x80) {
    *(ptr++) = static_cast<char>(v | 0x80);
    v >>= 7;
  }//Varint 的思想：每个字节拿出 7 位存数字，剩下的最高位充当续接标记。
  *(ptr++) = static_cast<char>(v);
  dst->append(buf, static_cast<size_t>(ptr - buf));
}

void PutVarint64(std::string* dst, uint64_t v) { // v -> len(key)
  char buf[10];//uint64_t需要64位二进制表示，而varint每个字节只有7个有效位，所以64/7上取整为10 ，于是最多需要10字节来保存
  char* ptr = buf;//一个字符就是一个字节。所以这里用char*来标记每个字节内存的位置
  while (v >= 0x80) {// 0x80 = 1000 0000, 即2^7=128，8bit = 1Byte，v >= 128时，说明需要更多字节来表示这个数字
    *(ptr++) = static_cast<char>(v | 0x80);//把这个字节的最高位设为1，同时把v的低7位存入这个字节。因为1|0=1，0|0=0，低7位无论如何都会保留
	v >>= 7;//继续取下一个7位有效位，右移7位
  }
  *(ptr++) = static_cast<char>(v);//最后一个字节直接存下来最后剩余的数
  dst->append(buf, static_cast<size_t>(ptr - buf));//buf指针指向的是数组的起始位置，ptr指针指向的是数组的末尾位置，ptr - buf就是写入了多少字节。
}//这样得到的就是小端编码，即：300 = 0x12C，则编码为 0xAC 0x02，低位在前，高位在后。(0x2C|0x80 = 0x1AC)

void PutLengthPrefixedSlice(std::string* dst, const Slice& value) {
  PutVarint32(dst, static_cast<uint32_t>(value.size()));
  dst->append(value.data(), value.size());//就是在字符串前面加上一个长度前缀，长度前缀是一个 varint32，表示后面数据的长度。
}

const char* GetVarint32Ptr(const char* p, const char* limit, uint32_t* value) {//就是上面的逆向解码。p代表当前需要解码的字节位置,limit:允许读取区域的结束位置
  uint32_t result = 0;
  for (uint32_t shift = 0; shift <= 28 && p < limit; shift += 7) {//每次循环取7位有效位，最多取4次，4*7=28位，uint32_t最大是32位，所以最多取32/7=4次
    const uint32_t byte = static_cast<uint8_t>(*p);
    ++p;
	if (byte & 0x80) {//说明这个字节的最高位是1 => 还有后续字节需要读取！
      result |= ((byte & 0x7f) << shift);//0x7f = 0111 1111, 取出低7位有效位，左移shift位后与result做或运算，保存到result中
    } else {
      result |= (byte << shift);
      *value = result;
	  return p;//!这里返回下一个未读取字节的位置
    }
  } 
  return nullptr;
}

const char* GetVarint64Ptr(const char* p, const char* limit, uint64_t* value) {
  uint64_t result = 0;
  for (uint32_t shift = 0; shift <= 63 && p < limit; shift += 7) {
    const uint64_t byte = static_cast<uint8_t>(*p);
    ++p;
    if (byte & 0x80) {
      result |= ((byte & 0x7f) << shift);
    } else {
      result |= (byte << shift);
      *value = result;
      return p;
    }
  }
  return nullptr;
}

bool GetVarint32(Slice* input, uint32_t* value) {
  const char* p = input->data();
  const char* limit = p + input->size();
  const char* q = GetVarint32Ptr(p, limit, value);
  if (q == nullptr) {
    return false;
  }
  *input = Slice(q, static_cast<size_t>(limit - q));//不需要复制剩下的数据，只需要调整 Slice 保存的地址和长度。
  return true;
}

bool GetVarint64(Slice* input, uint64_t* value) {
  const char* p = input->data();
  const char* limit = p + input->size();
  const char* q = GetVarint64Ptr(p, limit, value);
  if (q == nullptr) {
    return false;
  }
  *input = Slice(q, static_cast<size_t>(limit - q));
  return true;
}

bool GetLengthPrefixedSlice(Slice* input, Slice* result) {//Slice只做修改，而不做复制，避免了内存的开销。这里是上面PutLengthPrefixedSlice的逆向操作，先读取长度前缀，再读取对应长度的数据。
  uint32_t len = 0;
  if (!GetVarint32(input, &len) || input->size() < len) {//这里len的值已经更新
    return false;
  }
  *result = Slice(input->data(), len);
  input->remove_prefix(len);
  return true;
}

int VarintLength(uint64_t v) {
  int len = 1;
  while (v >= 0x80) {
    v >>= 7;
    ++len;
  }
  return len;
}

char* EncodeVarint32(char* dst, uint32_t v) {
  while (v >= 0x80) {
    *(dst++) = static_cast<char>(v | 0x80);
    v >>= 7;
  }
  *(dst++) = static_cast<char>(v);
  return dst;
}

char* EncodeVarint64(char* dst, uint64_t v) {
  while (v >= 0x80) {
    *(dst++) = static_cast<char>(v | 0x80);
    v >>= 7;
  }
  *(dst++) = static_cast<char>(v);
  return dst;
}

void EncodeFixed64(char* dst, uint64_t value) {
  std::memcpy(dst, &value, sizeof(value));
}

void EncodeFixed32(char* dst, uint32_t value) {
  std::memcpy(dst, &value, sizeof(value));
}

}  // namespace minikv
