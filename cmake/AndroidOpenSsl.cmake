# HTTPS on Android (updates, the Features window, bug reports): Qt opens OpenSSL at run time and the
# system has none for programs to use, so the APK brings it. Built by KDAB (Apache-2.0), a pinned
# commit, checked by hash.
set(_openssl_commit b71f1470962019bd89534a2919f5925f93bc5779)
set(_openssl_sha256_arm64-v8a_crypto 1e6c12ae0c2dadfe9d178d7f80f0ab248a1877a234066098bf5594e5205e5740)
set(_openssl_sha256_arm64-v8a_ssl 01d2bd0baac626efd3309f35f99c4b826dd9b885a7e4d14d5b12b3603d3a407f)
set(_openssl_sha256_armeabi-v7a_crypto a9d5352e52600e1c1c05d12e3112a479af7a2a3287760e3fcde432a423266b19)
set(_openssl_sha256_armeabi-v7a_ssl a1a9fda0b13d93a30cf103f993c080eafc6e1dee249e1a29d68cd7616dc052a4)

function(utau_add_android_openssl target)
    if(NOT DEFINED _openssl_sha256_${ANDROID_ABI}_ssl)
        message(WARNING "No OpenSSL for ${ANDROID_ABI}: the APK will have no HTTPS")
        return()
    endif()
    set(libs)
    foreach(name crypto ssl) # libssl needs libcrypto loaded first
        set(file ${PROJECT_BINARY_DIR}/openssl/${ANDROID_ABI}/lib${name}_3.so)
        file(DOWNLOAD
            https://raw.githubusercontent.com/KDAB/android_openssl/${_openssl_commit}/ssl_3/${ANDROID_ABI}/lib${name}_3.so
            ${file} EXPECTED_HASH SHA256=${_openssl_sha256_${ANDROID_ABI}_${name}})
        list(APPEND libs ${file})
    endforeach()
    set_property(TARGET ${target} APPEND PROPERTY QT_ANDROID_EXTRA_LIBS ${libs})
endfunction()
