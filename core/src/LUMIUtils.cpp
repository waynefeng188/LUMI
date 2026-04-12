//
//  AIKitUtils.cpp
//  Do
//
//  Created by 储佳佳 on 2020/4/10.
//  Copyright © 2020 储佳佳. All rights reserved.
//

#include "LUMIUtils.h"
#include "net/uri/URI.h"
#include "mbedtls/md.h"
#include "mbedtls/platform.h"
#include <time.h>
#include "json/json.h"
#include <algorithm>

namespace LUMI {

// url encode
unsigned char toHex(unsigned char x)
{
	return  x > 9 ? x + 55 : x + 48;
}

unsigned char fromHex(unsigned char x)
{
	unsigned char y = 0;
	if (x >= 'A' && x <= 'Z')
		y = x - 'A' + 10;
	else if (x >= 'a' && x <= 'z')
		y = x - 'a' + 10;
	else if (x >= '0' && x <= '9')
		y = x - '0';

	return y;
}

std::string UrlEncode(const std::string& url)
{
	std::string strTemp = "";
	size_t length = url.length();

	for (size_t i = 0; i < length; i++)
	{
		if (isalnum((unsigned char)url[i]) ||
			(url[i] == '-') ||
			(url[i] == '_') ||
			(url[i] == '.') ||
			(url[i] == '~'))
			strTemp += url[i];
		else if (url[i] == ' ')
			strTemp += "+";
		else
		{
			strTemp += '%';
			strTemp += toHex((unsigned char)url[i] >> 4);
			strTemp += toHex((unsigned char)url[i] % 16);
		}
	}
	return strTemp;
}

// base64_encode
static inline bool is_base64(unsigned char c)
{
	return (isalnum(c) || (c == '+') || (c == '/'));
}

static const std::string base64_chars = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
std::string base64_encode(const unsigned char* bytes_to_encode, size_t in_len)
{
	std::string ret;
	int i = 0;
	int j = 0;
	unsigned char char_array_3[3];
	unsigned char char_array_4[4];

	while (in_len--) {
		char_array_3[i++] = *(bytes_to_encode++);
		if (i == 3) {
			char_array_4[0] = (char_array_3[0] & 0xfc) >> 2;
			char_array_4[1] = ((char_array_3[0] & 0x03) << 4) + ((char_array_3[1] & 0xf0) >> 4);
			char_array_4[2] = ((char_array_3[1] & 0x0f) << 2) + ((char_array_3[2] & 0xc0) >> 6);
			char_array_4[3] = char_array_3[2] & 0x3f;

			for (i = 0; (i < 4); i++)
				ret += base64_chars[char_array_4[i]];
			i = 0;
		}
	}

	if (i)
	{
		for (j = i; j < 3; j++)
			char_array_3[j] = '\0';

		char_array_4[0] = (char_array_3[0] & 0xfc) >> 2;
		char_array_4[1] = ((char_array_3[0] & 0x03) << 4) + ((char_array_3[1] & 0xf0) >> 4);
		char_array_4[2] = ((char_array_3[1] & 0x0f) << 2) + ((char_array_3[2] & 0xc0) >> 6);
		char_array_4[3] = char_array_3[2] & 0x3f;

		for (j = 0; (j < i + 1); j++)
			ret += base64_chars[char_array_4[j]];

		while ((i++ < 3))
			ret += '=';
	}

	return ret;
}

std::string base64_decode(const std::string& encoded_string)
{
	auto in_len = encoded_string.size();
	int i = 0;
	int j = 0;
	int in_ = 0;
	unsigned char char_array_4[4], char_array_3[3];
	std::string ret;

	while (in_len-- && ( encoded_string[in_] != '=') && is_base64(encoded_string[in_]))
	{
		char_array_4[i++] = encoded_string[in_]; in_++;
		if (i ==4)
		{
			for (i = 0; i <4; i++)
				char_array_4[i] = base64_chars.find(char_array_4[i]);

			char_array_3[0] = (char_array_4[0] << 2) + ((char_array_4[1] & 0x30) >> 4);
			char_array_3[1] = ((char_array_4[1] & 0xf) << 4) + ((char_array_4[2] & 0x3c) >> 2);
			char_array_3[2] = ((char_array_4[2] & 0x3) << 6) + char_array_4[3];

			for (i = 0; (i < 3); i++)
				ret += char_array_3[i];
			i = 0;
		}
	}

	if (i)
	{
		for (j = i; j <4; j++)
			char_array_4[j] = 0;

		for (j = 0; j <4; j++)
			char_array_4[j] = base64_chars.find(char_array_4[j]);

		char_array_3[0] = (char_array_4[0] << 2) + ((char_array_4[1] & 0x30) >> 4);
		char_array_3[1] = ((char_array_4[1] & 0xf) << 4) + ((char_array_4[2] & 0x3c) >> 2);
		char_array_3[2] = ((char_array_4[2] & 0x3) << 6) + char_array_4[3];

		for (j = 0; (j < i - 1); j++) ret += char_array_3[j];
	}

	return ret;
}
// GMT date time
std::string generateGmtTime()
{
	time_t now = time(NULL);
	char buf[128] = { 0 };
	strftime(buf, 127, "%a, %d %b %Y %H:%M:%S GMT", gmtime(&now));
	return std::string(buf);
}

void hmacWithSha256(const unsigned char *key, size_t keylen, const unsigned char *msg, size_t msglen, unsigned char digest[32])
{
	mbedtls_md_context_t ctx;
	
	mbedtls_md_init(&ctx);
	mbedtls_md_setup(&ctx, mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), 1);

	mbedtls_md_hmac_starts(&ctx, key, keylen);
	mbedtls_md_hmac_update(&ctx, msg, msglen);
	mbedtls_md_hmac_finish(&ctx, digest);
	
	mbedtls_md_free(&ctx);
}

void hmacWithSha1(const unsigned char *key, size_t keylen, const unsigned char *msg, size_t msglen, unsigned char digest[32])
{
	mbedtls_md_context_t ctx;
	
	mbedtls_md_init(&ctx);
	mbedtls_md_setup(&ctx, mbedtls_md_info_from_type(MBEDTLS_MD_SHA1), 1);

	mbedtls_md_hmac_starts(&ctx, key, keylen);
	mbedtls_md_hmac_update(&ctx, msg, msglen);
	mbedtls_md_hmac_finish(&ctx, digest);
	
	mbedtls_md_free(&ctx);
}

std::string wsCreateKey()
{
	int key1 = rand() % 65536;
	int key2 = rand() % 65536;
	int key3 = rand() % 65536;
	int key4 = rand() % 65536;

	char key[17] = {'\0'};
	sprintf(key, "%04x%04x%04x%04x", key1, key2, key3, key4);
	return base64_encode((const unsigned char*)key, 17);
}

std::string assembleAuthUrl(std::string& host, std::string& path, std::string& secret, std::string& apiKey)
{
	std::string callUrl;
	std::string request_line = "GET " + path + " HTTP/1.1";
	std::string gmtTime = generateGmtTime();
	std::string sign = "host: " + host + "\n" + "date: " + gmtTime + "\n" + request_line;
	
	unsigned char mac[32] = {0};
	hmacWithSha256((const unsigned char*)secret.c_str(), secret.length(), (const unsigned char*)sign.c_str(), sign.length(), mac);
	
	std::string encodeSignature = base64_encode(mac, 32);
	std::string authorizationOrgin = "api_key=\"" + apiKey + "\"," +
			"algorithm=\"hmac-sha256\"," +
			"headers=\"host date request-line\"," +
			"signature=\"" + encodeSignature + "\"";
	
	std::string encodeAuthorization = base64_encode((const unsigned char*)authorizationOrgin.c_str(), authorizationOrgin.length());
	std::string authUrl = "authorization=" + encodeAuthorization + "&host=" + host + "&date=" + gmtTime;

	URI::encode(authUrl, "?#", callUrl);
	
	return callUrl;
}

std::string assembleAuthUrl(const std::string& url, const std::string& apiKey, const std::string& apiSecret)
{
	URI uri(url);
	std::string date = generateGmtTime();
	std::string host = uri.getHost();
	std::string requestLine = "GET " + uri.getPath() + " HTTP/1.1";
	std::string signString = "host: " + host + "\n" + "date: " + date + "\n" + requestLine;
	
	unsigned char digest[32] = {0};
	hmacWithSha256((unsigned char*)apiSecret.c_str(), apiSecret.length(), (unsigned char*)signString.c_str(), signString.length(), digest);

	// digest with base64
	std::string sha = base64_encode((const unsigned char*)digest, 32);;

	std::string authUrl = "api_key=\"" + apiKey + "\"," + "algorithm=\"hmac-sha256\"," + "headers=\"host date request-line\"," + "signature=\"" + sha + "\"";
	// authUrl with base64
	std::string authorization = base64_encode((const unsigned char *)authUrl.c_str(), authUrl.length());
	std::string callUrl = "authorization=" + authorization + "&host=" + host + "&date=" + date;
	std::string paramUrl;
	URI::encode(callUrl, "?#", paramUrl);

	return (url + "?" + paramUrl);
}


Json::Value string2jsoncpp(const std::string& input,bool *error)
{
	Json::Value jsonVal;
	JSONCPP_STRING err;
	Json::CharReaderBuilder builder;
	const std::unique_ptr<Json::CharReader> reader(builder.newCharReader());

	if(!reader->parse(input.c_str(), input.c_str() + input.length(), &jsonVal, &err))
	{
		*error = true;
	}
	*error = false;
	return jsonVal;
}

std::string jsoncpp2string(Json::Value val)
{
	Json::StreamWriterBuilder writer;
    return Json::writeString(writer, val);
}


std::string eraseFormate(std::string styleString) 
{
 	styleString.erase(std::remove(styleString.begin(), styleString.end(), '\n'), styleString.end());
	styleString.erase(std::remove(styleString.begin(), styleString.end(), ' '), styleString.end());
	styleString.erase(std::remove(styleString.begin(), styleString.end(), '\r'), styleString.end());
	styleString.erase(std::remove(styleString.begin(), styleString.end(), '\t'), styleString.end());
	return styleString;
}
}
