//
//  LUMIUtils.h
//  LUMI中使用的一些常用方法汇总
//
//  Created by xbfeng on 2020/4/10.
//  Copyright © 2020 xbfeng. All rights reserved.
//

#ifndef LUMIUtils_h
#define LUMIUtils_h
#include <string>
#include "json/json.h"
namespace LUMI {

// url encode
unsigned char toHex(unsigned char x);
unsigned char fromHex(unsigned char x);
std::string UrlEncode(const std::string& url);

// base64_encode
std::string base64_encode(const unsigned char* bytes_to_encode, size_t in_len);
std::string base64_decode(const std::string& encoded_string);

// GMT date time
std::string generateGmtTime();

// hmac-sha256
void hmacWithSha256(const unsigned char *key, size_t keylen, const unsigned char *msg, size_t msglen, unsigned char digest[32]);

// assembleUrl
std::string assembleAuthUrl(std::string& host, std::string& path, std::string& secret, std::string& apiKey);
std::string assembleAuthUrl(const std::string& url, const std::string& apiKey, const std::string& apiSecret);

// create ws key
std::string wsCreateKey();

//json transfer to cpp 
Json::Value string2jsoncpp(const std::string& input,bool *returnVal);
std::string jsoncpp2string(Json::Value val);

std::string eraseFormate(std::string styleString);
}

#endif /* LUMIUtils_h */
