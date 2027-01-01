/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ENTELEA_DIGEST_H
#define ENTELEA_DIGEST_H

#include <entelea/bytes.h>

/* 公共表示的编号。使用方先按所属格式映射，不能仅凭长度认定算法。 */
enum {
	ENTELEA_DIGEST_SHA256 = 1,
	ENTELEA_SHA256_BYTES = 32,
};

/**
 * struct entelea_digest_ref - 已界定范围的摘要引用
 * @algorithm_id: 按来源格式映射后的算法编号，仅支持完整 SHA-256。
 * @byte_length: 来源声明的摘要字节数。固定格式由其合同给出。
 * @bytes: 独立取得的实际可读范围，不能用未经核对的声明长度填充。
 *
 * 只按原顺序解释字节，不改变端序。调用方负责借用期限、规范输入、
 * 算法准入和可信来源。摘要相同不能证明主体身份或操作资格。
 */
struct entelea_digest_ref {
	uint32_t algorithm_id;
	uint32_t byte_length;
	struct entelea_bytes bytes;
};

/**
 * entelea_digest_validate() - 核对算法、声明长度与实际范围
 * @ref: 仅在调用期间借用的只读描述。提供方保证范围有效且稳定。
 *
 * Return: 完整且匹配返回 ENTELEA_OK。空指针、未知算法、截断或
 * 多余字节返回 ENTELEA_E_INVALID。此处不重新计算摘要。
 */
entelea_result_t
entelea_digest_validate(const struct entelea_digest_ref *ref);

/**
 * entelea_digest_equal() - 比较两份格式合法的公开内容摘要
 * @left: 第一份只读引用，含声明和实际范围。
 * @right: 同一语义对象的另一份引用。两份输入只借用到返回。
 * @out: 调用方独占的独立输出，失败时保留原值。
 *
 * Return: 任一参数或摘要非法返回 ENTELEA_E_INVALID。
 * 成功比较返回 ENTELEA_OK，内容不同时写 false，由领域裁决后果。
 * 不用于比较密钥或认证令牌。
 */
entelea_result_t entelea_digest_equal(const struct entelea_digest_ref *left,
				      const struct entelea_digest_ref *right,
				      bool *out);

#endif /* ENTELEA_DIGEST_H */
