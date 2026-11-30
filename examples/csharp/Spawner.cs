using UnityEngine;
using System;

// Spawner: copies the Coin object (Coin Prefab, set in the Inspector) once a second with Instantiate, turns each
// copy with a Quaternion, colours it and destroys it three seconds later. It also shows try / catch with
// int.Parse (type a word into Max Coins to see the catch), InvokeRepeating and string.Format.
public class Spawner : MonoBehaviour
{
    [Tooltip("The object to copy: drag one from the Hierarchy")]
    public GameObject coinPrefab;
    [Tooltip("How many coins to make, as text")]
    public string maxCoins = "5";
    public float radius = 2.5f;

    private int limit;
    private int spawned;

    void Start()
    {
        try
        {
            limit = int.Parse(maxCoins);
        }
        catch (FormatException e)
        {
            limit = 3;
            Debug.LogWarning($"Max Coins isn't a whole number ({e.Message}), so the spawner makes {limit}");
        }
        InvokeRepeating(nameof(Spawn), 0.5f, 1f);
    }

    void Spawn()
    {
        if (coinPrefab == null)
        {
            Debug.LogWarning("The spawner has nothing to copy: set Coin Prefab in the Inspector");
            CancelInvoke();
            return;
        }
        if (spawned >= limit)
        {
            CancelInvoke(nameof(Spawn));
            Debug.Log($"Spawner made {spawned} coins and stops");
            return;
        }
        Quaternion turn = Quaternion.Euler(0f, spawned * 360f / limit, 0f);
        Vector3 place = transform.position + turn * Vector3.forward * radius;
        GameObject coin = Instantiate(coinPrefab, place, turn);
        coin.name = "Coin " + (spawned + 1);
        coin.SetActive(true);
        coin.GetComponent<Renderer>().material.color = Color.Lerp(Color.yellow, Color.red, (float)spawned / limit);
        Destroy(coin, 3f);
        spawned++;
        Debug.Log(string.Format("Spawner made {0} at {1:F0} degrees", coin.name, spawned * 360f / limit - 360f / limit));
    }

    void Update()
    {
        // turn the spawner itself a little every frame: a Quaternion times a Quaternion is one turn after the other
        transform.rotation *= Quaternion.AngleAxis(45f * Time.deltaTime, Vector3.up);
    }
}
