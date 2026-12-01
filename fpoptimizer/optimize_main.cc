#include "fpconfig.hh"
#include "fparser.hh"
#include "extrasrc/fptypes.hh"

#include "codetree.hh"
#include "optimize.hh"

#include "optimize_finalpass.hh"

#include <cassert>

#ifdef FP_SUPPORT_OPTIMIZER

template<typename Value_t>
void FunctionParserBase<Value_t>::Optimize()
{
    using namespace FPoptimizer_CodeTree;

    //std::cerr << "INPUT:\n"; PrintByteCode(std::cerr); std::flush(std::cerr);

#if 1
    CopyOnWrite();

    //PrintByteCode(std::cout);
    /*std::fprintf(stderr,
        "O:refCount:%u mVarCount:%u mfuncPtrs:%u mFuncParsers:%u mByteCode:%u mImmed:%u\n",
        mData->mReferenceCounter,
        mData->mVariablesAmount,
        (unsigned)mData->mFuncPtrs.size(),
        (unsigned)mData->mFuncParsers.size(),
        (unsigned)mData->mByteCode.size(),
        (unsigned)mData->mImmed.size()
    );*/

    CodeTree<Value_t> tree;
    tree.GenerateFrom(*mData);

    FPoptimizer_Optimize::ApplyGrammars(tree);

    std::vector<unsigned> byteCode;
    std::vector<Value_t> immed;
    size_t stacktop_max = 0;
    tree.SynthesizeByteCode(byteCode, immed, stacktop_max);
#else
    std::vector<unsigned> byteCode = mData->mByteCode;
    std::vector<Value_t> immed = mData->mImmed;
    std::size_t stacktop_max = 999;
#endif

    /*std::cout << std::flush;
    std::cerr << std::flush;
    fprintf(stderr, "Estimated stacktop %u\n", (unsigned)stacktop_max);
    fflush(stderr);*/

#if 1
    //std::cerr << "GOT THIS:\n";
    //mData->mByteCode = byteCode; mData->mImmed = immed; PrintByteCode(std::cerr); std::flush(std::cerr);
    stacktop_max = PostProcess(byteCode, immed,
        [&](std::size_t funcno)
        {
            assert(funcno < mData->mFuncPtrs.size());
            return mData->mFuncPtrs[funcno].mNumParams;
        },
        [&](std::size_t funcno)
        {
            assert(funcno < mData->mFuncParsers.size());
            return mData->mFuncParsers[funcno].mNumParams;
        });
#endif

    if(mData->mStackSize != stacktop_max)
    {
        mData->mStackSize = unsigned(stacktop_max); // Note: Ignoring GCC warning here.
#if !defined(FP_USE_THREAD_SAFE_EVAL) && \
    !defined(FP_USE_THREAD_SAFE_EVAL_WITH_ALLOCA)
        mData->mStack.resize(stacktop_max);
#endif
    }

    mData->mByteCode.swap(byteCode);
    mData->mImmed.swap(immed);

    //PrintByteCode(std::cout);
}

#define FUNCTIONPARSER_INSTANTIATE_EMPTY_OPTIMIZE(type) \
    template<> void FunctionParserBase< type >::Optimize() {}

#define FUNCTIONPARSER_INSTANTIATE_OPTIMIZE(type) \
    template void FunctionParserBase<type>::Optimize();

#ifdef FP_SUPPORT_MPFR_FLOAT_TYPE
FUNCTIONPARSER_INSTANTIATE_OPTIMIZE(MpfrFloat)
#endif

#ifdef FP_SUPPORT_GMP_INT_TYPE
FUNCTIONPARSER_INSTANTIATE_OPTIMIZE(GmpInt)
#endif

#ifndef FP_DISABLE_DOUBLE_TYPE
FUNCTIONPARSER_INSTANTIATE_OPTIMIZE(double)
#endif

#ifdef FP_SUPPORT_FLOAT_TYPE
FUNCTIONPARSER_INSTANTIATE_OPTIMIZE(float)
#endif

#ifdef FP_SUPPORT_LONG_DOUBLE_TYPE
FUNCTIONPARSER_INSTANTIATE_OPTIMIZE(long double)
#endif

#ifdef FP_SUPPORT_LONG_INT_TYPE
FUNCTIONPARSER_INSTANTIATE_OPTIMIZE(long)
#endif

#ifdef FP_SUPPORT_COMPLEX_DOUBLE_TYPE
FUNCTIONPARSER_INSTANTIATE_OPTIMIZE(std::complex<double>)
#endif

#ifdef FP_SUPPORT_COMPLEX_FLOAT_TYPE
FUNCTIONPARSER_INSTANTIATE_OPTIMIZE(std::complex<float>)
#endif

#ifdef FP_SUPPORT_COMPLEX_LONG_DOUBLE_TYPE
FUNCTIONPARSER_INSTANTIATE_OPTIMIZE(std::complex<long double>)
#endif

#endif // FP_SUPPORT_OPTIMIZER
