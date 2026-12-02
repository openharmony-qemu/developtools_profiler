/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2021. All rights reserved.
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */
#include <gtest/gtest.h>

#include "ftrace_field_parser.h"
#include "securec.h"

using FTRACE_NS::FIELD_TYPE_FIXEDCSTRING;
using FTRACE_NS::FIELD_TYPE_INT32;
using FTRACE_NS::FieldFormat;
using FTRACE_NS::FtraceFieldParser;
using testing::ext::TestSize;

namespace {
constexpr int NROUNDS = 20;

class FtraceFieldParserTest : public ::testing::Test {
protected:
    std::vector<uint8_t> buffer_;
    std::vector<FieldFormat> formats_;

    void AppendInt(int value)
    {
        size_t offset = buffer_.size();
        buffer_.resize(buffer_.size() + sizeof(value));
        if (memcpy_s(&buffer_[offset], buffer_.capacity() - offset, &value, sizeof(value))) {
            EXPECT_TRUE(false);
            return;
        }
        FieldFormat format = {};
        format.offset = offset;
        format.size = sizeof(value);
        format.isSigned = true;
        format.filedType = FIELD_TYPE_INT32;
        formats_.push_back(format);
    }

    void AppendString(const std::string& str)
    {
        size_t offset = buffer_.size();
        buffer_.resize(buffer_.size() + str.size());
        if (memcpy_s(&buffer_[offset], buffer_.capacity() - offset, &str[0], str.size())) {
            EXPECT_TRUE(false);
            return;
        }
        FieldFormat format = {};
        format.offset = offset;
        format.size = str.size();
        format.isSigned = true;
        format.filedType = FIELD_TYPE_FIXEDCSTRING;
        formats_.push_back(format);
    }

    void SetUp() override {}

    void TearDown() override {}
};

/*
 * @tc.name: ParseIntField1
 * @tc.desc: test FtraceFieldParser::ParseIntField with normal case.
 * @tc.type: FUNC
 */
HWTEST_F(FtraceFieldParserTest, ParseIntField1, TestSize.Level0)
{
    for (int i = 0; i < NROUNDS; i++) {
        int expect = i + 1;
        AppendInt(expect);
        int actual = FtraceFieldParser::ParseIntField<int>(formats_[i], buffer_.data(), buffer_.size());
        EXPECT_EQ(actual, expect);
    }
}

/*
 * @tc.name: ParseIntField2
 * @tc.desc: test FtraceFieldParser::ParseIntField with normal case.
 * @tc.type: FUNC
 */
HWTEST_F(FtraceFieldParserTest, ParseIntField2, TestSize.Level0)
{
    for (int i = 0; i < NROUNDS; i++) {
        int expect = i + 1;
        AppendInt(expect);
        int actual = FtraceFieldParser::ParseIntField<int>(formats_, i, buffer_.data(), buffer_.size());
        EXPECT_EQ(actual, expect);
    }
}

/*
 * @tc.name: ParseStrField1
 * @tc.desc: test FtraceFieldParser::ParseIntField with normal case.
 * @tc.type: FUNC
 */
HWTEST_F(FtraceFieldParserTest, ParseStrField1, TestSize.Level0)
{
    for (int i = 0; i < NROUNDS; i++) {
        std::string expect = std::to_string(i + 1);
        AppendString(expect);
        std::string actual = FtraceFieldParser::ParseStrField(formats_[i], buffer_.data(), buffer_.size());
        EXPECT_EQ(actual, expect);
    }
}

/*
 * @tc.name: ParseStrField2
 * @tc.desc: test FtraceFieldParser::ParseIntField with normal case.
 * @tc.type: FUNC
 */
HWTEST_F(FtraceFieldParserTest, ParseStrField2, TestSize.Level0)
{
    for (int i = 0; i < NROUNDS; i++) {
        std::string expect = std::to_string(i + 1);
        AppendString(expect);
        std::string actual = FtraceFieldParser::ParseStrField(formats_, i, buffer_.data(), buffer_.size());
        EXPECT_EQ(actual, expect);
    }
}

/*
 * @tc.name: ParseVectorIntFieldOutOfBounds
 * @tc.desc: test ParseVectorIntField with field size larger than the actual event data;
 *           reads must be bounded by the data size and never read out of bounds.
 * @tc.type: FUNC
 */
HWTEST_F(FtraceFieldParserTest, ParseVectorIntFieldOutOfBounds, TestSize.Level0)
{
    // buffer holds only one 8-byte element
    std::vector<uint8_t> data(sizeof(unsigned long), 0xAB);
    std::vector<FieldFormat> fields;
    FieldFormat format = {};
    format.offset = 0;
    // malicious/corrupted format claims 1024 elements while the data has only one
    format.size = sizeof(unsigned long) * 1024;
    format.filedType = FTRACE_NS::FIELD_TYPE_INT64;
    fields.push_back(format);

    auto values = FtraceFieldParser::ParseVectorIntField<uint64_t>(fields, 0, data.data(), data.size());
    // only the bytes actually present in the buffer may be returned
    EXPECT_EQ(values.size(), 1u);
    if (values.size() == 1) {
        EXPECT_EQ(values[0], 0xABABABABABABABABULL);
    }
}

/*
 * @tc.name: ParseVectorIntFieldOffsetOutOfBounds
 * @tc.desc: test ParseVectorIntField with a field offset beyond the event data.
 * @tc.type: FUNC
 */
HWTEST_F(FtraceFieldParserTest, ParseVectorIntFieldOffsetOutOfBounds, TestSize.Level0)
{
    std::vector<uint8_t> data(sizeof(unsigned long), 0x11);
    std::vector<FieldFormat> fields;
    FieldFormat format = {};
    format.offset = 4096; // far beyond data.size()
    format.size = sizeof(unsigned long);
    format.filedType = FTRACE_NS::FIELD_TYPE_INT64;
    fields.push_back(format);

    auto values = FtraceFieldParser::ParseVectorIntField<uint64_t>(fields, 0, data.data(), data.size());
    EXPECT_TRUE(values.empty());
}

/*
 * @tc.name: ParseVectorIntFieldNormal
 * @tc.desc: test ParseVectorIntField with a well-formed field.
 * @tc.type: FUNC
 */
HWTEST_F(FtraceFieldParserTest, ParseVectorIntFieldNormal, TestSize.Level0)
{
    std::vector<uint8_t> data;
    uint64_t expect[] = {1, 2, 3};
    for (auto v : expect) {
        size_t offset = data.size();
        data.resize(data.size() + sizeof(uint64_t));
        ASSERT_EQ(memcpy_s(data.data() + offset, sizeof(uint64_t), &v, sizeof(uint64_t)), EOK);
    }
    std::vector<FieldFormat> fields;
    FieldFormat format = {};
    format.offset = 0;
    format.size = sizeof(expect);
    format.filedType = FTRACE_NS::FIELD_TYPE_INT64;
    fields.push_back(format);

    auto values = FtraceFieldParser::ParseVectorIntField<uint64_t>(fields, 0, data.data(), data.size());
    ASSERT_EQ(values.size(), 3u);
    EXPECT_EQ(values[0], 1u);
    EXPECT_EQ(values[1], 2u);
    EXPECT_EQ(values[2], 3u);
}
} // namespace
