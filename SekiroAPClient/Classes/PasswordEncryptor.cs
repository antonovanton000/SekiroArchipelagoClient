using System;
using System.Collections.Generic;
using System.IO;
using System.Security.Cryptography;
using System.Text;

namespace SekiroAPClient.Classes
{
    public class PasswordEncryptor
    {
        public static string EncryptPassword(string plainText)
        {
            using (Aes aes = Aes.Create())
            {
                aes.Key = System.Text.Encoding.UTF8.GetBytes("SekiroAPClient");                

                using (MemoryStream ms = new MemoryStream())
                {                    
                    ms.Write(aes.IV, 0, aes.IV.Length);

                    using (ICryptoTransform encryptor = aes.CreateEncryptor())
                    using (CryptoStream cs = new CryptoStream(ms, encryptor, CryptoStreamMode.Write))
                    using (StreamWriter sw = new StreamWriter(cs))
                    {
                        sw.Write(plainText);
                    }                    
                    return Convert.ToBase64String(ms.ToArray());
                }
            }
        }

        public static string DecryptPassword(string combinedBase64)
        {
            byte[] combinedBytes = Convert.FromBase64String(combinedBase64);

            using (Aes aes = Aes.Create())
            {
                aes.Key = System.Text.Encoding.UTF8.GetBytes("SekiroAPClient");
                
                int ivLength = aes.BlockSize / 8;
                byte[] iv = new byte[ivLength];
                Array.Copy(combinedBytes, 0, iv, 0, iv.Length);
                aes.IV = iv;

                int ciphertextLength = combinedBytes.Length - ivLength;
                byte[] ciphertext = new byte[ciphertextLength];
                Array.Copy(combinedBytes, ivLength, ciphertext, 0, ciphertext.Length);

                using (MemoryStream ms = new MemoryStream(ciphertext))
                using (ICryptoTransform decryptor = aes.CreateDecryptor())
                using (CryptoStream cs = new CryptoStream(ms, decryptor, CryptoStreamMode.Read))
                using (StreamReader sr = new StreamReader(cs))
                {
                    return sr.ReadToEnd();
                }
            }
        }
    }
}
