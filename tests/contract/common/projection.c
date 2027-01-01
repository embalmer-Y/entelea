/* SPDX-License-Identifier: Apache-2.0 */
#include <entelea/encoding.h>

#include <inttypes.h>
#include <stdio.h>

/*
 * 仅供跨语言互测的端口。首字节为版本，之后每项为编号、长度、
 * 数据。前三项各一次，128 是唯一允许丢弃的附注，不能影响控制值。
 * 真实动作、账本及权限字段均不使用这套测试格式。
 */
enum {
	RESULT = 1,
	SEQUENCE = 2,
	LABEL = 3,
	NOTE = 128,
};

/*
 * 标签限定为一个 Unicode 标量。按长度检查首字节和延续字节，
 * 排除过长编码、代理区及最大标量之外的值。
 */
static bool scalar(struct entelea_bytes label)
{
	const uint8_t *data = label.data;
	size_t length = label.size, i;

	if (!length || length > 4)
		return false;
	for (i = 1; i < length; i++)
		if ((data[i] & 0xc0) != 0x80)
			return false;
	if (length == 1)
		return data[0] < 0x80;
	if (length == 2)
		return data[0] >= 0xc2 && data[0] <= 0xdf;
	if (length == 3)
		return data[0] >= 0xe0 && data[0] <= 0xef &&
		       (data[0] != 0xe0 || data[1] >= 0xa0) &&
		       (data[0] != 0xed || data[1] < 0xa0);
	return data[0] >= 0xf0 && data[0] <= 0xf4 &&
	       (data[0] != 0xf0 || data[1] >= 0x90) &&
	       (data[0] != 0xf4 || data[1] < 0x90);
}

/* 每个字段在自己的子视图内读取，短字段不能向下一项借字节。 */
static bool decode(struct entelea_bytes input, entelea_result_t *result,
		   uint64_t *sequence)
{
	bool seen[256] = { false };
	size_t pos = 1;

	if (!input.size || input.data[0] != 1)
		return false;
	while (pos < input.size) {
		struct entelea_bytes header, part;
		size_t field = 0;
		uint8_t id;

		if (entelea_bytes_read(input, 2, &pos, &header))
			return false;
		id = header.data[0];
		if (seen[id] || entelea_bytes_read(input, header.data[1],
						  &pos, &part))
			return false;
		seen[id] = true;
		switch (id) {
		case RESULT:
			if (entelea_read_result_be(part, &field, result) ||
			    field != part.size)
				return false;
			break;
		case SEQUENCE:
			if (entelea_read_u64_be(part, &field, sequence) ||
			    field != part.size)
				return false;
			break;
		case LABEL:
			if (!scalar(part))
				return false;
			break;
		case NOTE:
			break;
		default:
			return false;
		}
	}
	return seen[RESULT] && seen[SEQUENCE] && seen[LABEL];
}

/*
 * Python 写二进制输入。C 同时返回十进制解释和值的规范字节，
 * 防止读写两侧同时写反字节序、仅凭原样往返却误判为正确。
 */
int main(int argc, char **argv)
{
	uint8_t data[65], encoded[12];
	struct entelea_buffer output = { encoded, sizeof(encoded) };
	entelea_result_t result = 0;
	uint64_t sequence = 0;
	size_t size, pos = 0, i;
	FILE *file;
	bool error;

	if (argc != 2)
		return 2;
	file = fopen(argv[1], "rb");
	if (!file)
		return 2;
	size = fread(data, 1, sizeof(data), file);
	error = ferror(file) != 0;
	if (fclose(file) || error)
		return 2;
	if (size > 64 || !decode((struct entelea_bytes){ data, size },
				 &result, &sequence))
		return 1;
	if (entelea_write_result_be(output, &pos, result) ||
	    entelea_write_u64_be(output, &pos, sequence) || pos != 12)
		return 2;
	printf("%" PRId32 " %" PRIu64 " ", result, sequence);
	for (i = 0; i < pos; i++)
		printf("%02x", (unsigned int)encoded[i]);
	puts("");
	return 0;
}
