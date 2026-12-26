#include "sj.h"
#include "../svm/svm.h"

void SJERR_CallErr(const char* msg) {
    SVM_CallErr1(msg);
}
